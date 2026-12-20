#include "Port11/Ce140fDrive.hpp"

#include <algorithm>
#include <cctype>

// The frames as the PC-1403 ROM sends and reads them (bank 0A; PC-1403-Ref
// Shared/11-Pin-Port.md, CE-140F frames, with the ROM's routines named at
// each command). Every frame after select 41: command, parameters, sum
// (command and parameters); the answer: the status, then any data and their
// sum from the status on.

namespace c1403 {

namespace {

constexpr std::uint8_t kCr = 0x0D, kLf = 0x0A, kEof = 0x1A;
constexpr std::size_t kBlock = 256;
constexpr std::size_t kMaxItem = 80;      // characters of an INPUT# item
constexpr std::size_t kMaxListed = 255;   // FILES counts in one byte
constexpr std::uint64_t kMaxSize = 0xFFFFFF;

// The parameters after each command, the sum not counted.
std::size_t parameterCount(std::uint8_t command) {
    switch (command) {
    case 0x03: return 16;   // OPEN: name, mode, file
    case 0x05: case 0x0A: case 0x0E: return 14;   // a name
    case 0x06: case 0x07: case 0x09: return 0;
    case 0x0B: case 0x0D: return 28;   // two names
    case 0x0C: return 16;   // SET: name, two bytes
    case 0x10: return 15;   // name, 20
    case 0x11: return 4;    // 00/01, size (3)
    default: return 1;      // a file, a drive or 00/01
    }
}

std::uint8_t sumOf(std::uint8_t start, const std::vector<std::uint8_t>& bytes) {
    for (std::uint8_t b : bytes) start = static_cast<std::uint8_t>(start + b);
    return start;
}

std::vector<std::uint8_t> threeBytes(std::uint64_t v) {
    v = std::min(v, kMaxSize);
    return {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16)};
}

// The 11-character name of a name on the wire, "X:NNNNNNNN.EEE" from
// `at`: upper case; a '*' fills the rest of its field with '?'.
std::string shortName(const std::vector<std::uint8_t>& p, std::size_t at) {
    std::string out(11, ' ');
    auto field = [&](std::size_t from, std::size_t length, std::size_t to) {
        for (std::size_t i = 0; i < length; ++i) {
            const char c = static_cast<char>(std::toupper(p[at + from + i]));
            if (c == '*') {
                std::fill(out.begin() + static_cast<long>(to + i), out.begin() + static_cast<long>(to + length), '?');
                return;
            }
            out[to + i] = c;
        }
    };
    field(2, 8, 0);
    field(11, 3, 8);
    return out;
}

// "NAME.EXT", without the padding: for the log.
std::string shown(const std::string& name) {
    std::string base = name.substr(0, 8), ext = name.substr(8, 3);
    base.erase(base.find_last_not_of(' ') + 1);
    ext.erase(ext.find_last_not_of(' ') + 1);
    return ext.empty() ? base : base + "." + ext;
}

bool wildcard(const std::string& name) { return name.find('?') != std::string::npos; }

// COPY's target for one source file: a '?' in it takes the source's character.
std::string targetName(const std::string& from, std::string to) {
    for (std::size_t i = 0; i < to.size(); ++i)
        if (to[i] == '?') to[i] = from[i];
    return to;
}

// A text file written on the computer: CR LF and a bare LF become CR (the
// ROM drops LF and ends a line at CR); it ends at its first 1A, which is
// added when missing.
std::vector<std::uint8_t> asText(const std::vector<std::uint8_t>& in) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const std::uint8_t c = in[i];
        if (c == kEof) break;
        if (c == kLf) {
            if (i == 0 || in[i - 1] != kCr) out.push_back(kCr);
            continue;
        }
        out.push_back(c);
    }
    out.push_back(kEof);
    return out;
}

} // namespace

Ce140fDrive::Ce140fDrive(std::function<void(const std::string&, std::uint8_t)> log, std::string who,
                         std::uint32_t ticksPerSecond, std::uint64_t startTicks)
    : wire_(*this, ticksPerSecond, startTicks), log_(std::move(log)), who_{who, who} {}

const std::string& Ce140fDrive::whoOf(const Ce140fVolume* v) const {
    return v && volumes_[kY].get() == v ? who_[kY] : who_[kX];
}

const char* Ce140fDrive::meaning(std::uint8_t s) {
    switch (s) {
    case kNotFound: return "file not found";
    case kExists: return "the file exists";
    case kProtected: return "the file is protected";
    case kDiskFull: return "the disk is full";
    case kWriteProtected: return "the disk is write-protected";
    case kNoDisk: return "no disk";
    case kNotOpen: return "the file is not open";
    case kBadName: return "a name the drive cannot keep";
    case kBadSum: return "a wrong sum";
    case kUnknownCommand: return "an unknown command";
    case kRefused: return "the host drive does not format a folder";
    case kAlreadyOpen: return "the file number is open";
    case kWrongMode: return "the file is open the other way";
    case kIoError: return "the computer's file cannot be read or written";
    case kPastEnd: return "read past the end of the file";
    case kNotFormatted: return "the disk is not formatted (INIT it)";
    case kFileOpen: return "the file is open";
    default: return "an error";
    }
}

void Ce140fDrive::insert(int letter, std::unique_ptr<Ce140fVolume> v, std::string who) {
    mediumChanging(letter);
    volumes_[static_cast<std::size_t>(letter)] = std::move(v);
    if (!who.empty()) who_[static_cast<std::size_t>(letter)] = std::move(who);
}

void Ce140fDrive::mediumChanging(int letter) {
    const Ce140fVolume* v = volumes_[static_cast<std::size_t>(letter)].get();
    if (!v) return;
    for (int n = 2; n <= 7; ++n)   // written to the disk they were opened on
        if (files_[static_cast<std::size_t>(n)] && files_[static_cast<std::size_t>(n)]->volume == v) closeFile(n);
    if (listed_volume_ == v) {
        listing_.clear();
        listed_ = -1;
        listed_volume_ = nullptr;
    }
    if (loadVolume_ == v) {
        loading_.clear();
        loadPos_ = 0;
        loadVolume_ = nullptr;
    }
    if (saveVolume_ == v) {
        saveName_.clear();
        saveVolume_ = nullptr;
    }
    if (lastVolume_ == v) lastVolume_ = nullptr;
}

Ce140fVolume* Ce140fDrive::volumeFor(int letter) {
    Ce140fVolume* v = volumes_[static_cast<std::size_t>(letter)].get();
    if (letter == kY && (!v || !v->present())) v = volumes_[kX].get();   // Y: empty: X:'s disk
    markUse(v);
    lastVolume_ = v;
    return v;
}

void Ce140fDrive::markUse(const Ce140fVolume* v) {
    for (std::size_t i = 0; i < volumes_.size(); ++i)
        if (v && volumes_[i].get() == v) ++uses_[i];
}

Ce140fVolume* Ce140fDrive::ready(int letter, const std::string& what, bool formatting) {
    Ce140fVolume* v = volumeFor(letter);
    if (!v || !v->present()) {
        fail(kNoDisk, what);
        return nullptr;
    }
    if (!formatting && !v->formatted()) {
        fail(kNotFormatted, what);
        return nullptr;
    }
    return v;
}

// ── The link ────────────────────────────────────────────────────────────

void Ce140fDrive::selected(std::uint8_t code) {
    if (code == Ce140fWire::kSelectAlone) {   // cold start, power-off: the files closed
        closeAll();
        expect_ = Expect::Nothing;
        return;
    }
    expect_ = Expect::Command;
}

void Ce140fDrive::received(std::uint8_t b) {
    switch (expect_) {
    case Expect::Nothing:
        return;
    case Expect::Command:
        command_ = b;
        sum_ = b;
        params_.clear();
        paramCount_ = parameterCount(b);
        expect_ = Expect::Parameters;
        return;
    case Expect::Parameters:
        if (params_.size() < paramCount_) {
            params_.push_back(b);
            sum_ = static_cast<std::uint8_t>(sum_ + b);
            return;
        }
        expect_ = Expect::Nothing;
        if (b != sum_) return fail(kBadSum, "a frame");
        return frame(command_, params_);
    case Expect::SaveData: {
        const std::size_t length = std::min(kBlock, saveSize_ - saving_.size());
        if (block_.size() < length) {
            block_.push_back(b);
            return;
        }
        expect_ = Expect::Nothing;
        if (b != sumOf(status_, block_)) return fail(kBadSum, "SAVE " + shown(saveName_));
        saving_.insert(saving_.end(), block_.begin(), block_.end());
        block_.clear();
        if (saving_.size() < saveSize_) {
            answer(kOk);
            expect_ = Expect::SaveData;
            return;
        }
        markUse(saveVolume_);
        const VolumeError e = writeSave();
        if (e != VolumeError::None) return fail(volumeStatus(e), "SAVE " + shown(saveName_));
        return answer(kOk);
    }
    case Expect::TextData:
        if (sumNext_) {
            sumNext_ = false;
            expect_ = Expect::Nothing;
            if (b != sumOf(status_, block_)) return fail(kBadSum, "a text frame");
            return textEnded();
        }
        block_.push_back(b);
        // PRINT# ends at 00; SAVE ,A at LF, or the single 1A of the last frame.
        if (command_ == 0x15 ? b == 0x00 : (b == kLf || (b == kEof && block_.size() == 1))) sumNext_ = true;
        return;
    case Expect::DiskChange: {
        expect_ = Expect::Nothing;
        if (b != 0xFF) return;
        Ce140fVolume* to = ready(copyLetter_, "COPY");
        if (!to) return;
        const std::vector<Copy> copies = std::move(copies_);
        copies_.clear();
        for (const Copy& c : copies)
            if (const VolumeError e = to->write(c.to, c.bytes); e != VolumeError::None)
                return fail(volumeStatus(e), "COPY to " + shown(c.to));
        return answer(kOk);
    }
    case Expect::Continue: {
        expect_ = Expect::Nothing;
        if (b != 0xFF) return;   // 00: the array is full
        OpenFile* f = openFile(static_cast<std::uint8_t>(inputFrom_));
        std::vector<std::uint8_t> item;
        if (f)
            if (auto next = nextItem(*f, inputCommand_ == 0x20)) item = std::move(*next);
        item.push_back(0x00);
        // Each further element sums from 0 (the ROM clears its sum after FF).
        std::vector<std::uint8_t> out = item;
        out.push_back(sumOf(0, item));
        out.push_back(kOk);
        wire_.send(out);
        expect_ = Expect::Continue;
        return;
    }
    }
}

VolumeError Ce140fDrive::writeSave() { return saveVolume_ ? saveVolume_->write(saveName_, saving_) : VolumeError::Io; }

// ── Answers ─────────────────────────────────────────────────────────────

void Ce140fDrive::answer(std::uint8_t status) {
    status_ = status;
    wire_.send({status});
}

void Ce140fDrive::answer(std::uint8_t status, const std::vector<std::uint8_t>& data, bool closing) {
    status_ = status;
    std::vector<std::uint8_t> out{status};
    out.insert(out.end(), data.begin(), data.end());
    out.push_back(sumOf(status, data));
    if (closing) out.push_back(status);
    wire_.send(out);
}

void Ce140fDrive::fail(std::uint8_t status, const std::string& what) {
    if (log_) log_(whoOf(lastVolume_) + ": " + what + ": " + meaning(status) + ".", status);
    expect_ = Expect::Nothing;
    answer(status);
}

std::uint8_t Ce140fDrive::volumeStatus(VolumeError e) {
    switch (e) {
    case VolumeError::None: return kOk;
    case VolumeError::NotFound: return kNotFound;
    case VolumeError::Exists: return kExists;
    case VolumeError::Protected: return kProtected;
    case VolumeError::WriteProtected: return kWriteProtected;
    case VolumeError::DiskFull: return kDiskFull;
    case VolumeError::BadName: return kBadName;
    case VolumeError::Refused: return kRefused;
    case VolumeError::NotFormatted: return kNotFormatted;
    case VolumeError::Io: return kIoError;
    }
    return kIoError;
}

// ── Open files ──────────────────────────────────────────────────────────

Ce140fDrive::OpenFile* Ce140fDrive::openFile(std::uint8_t n) {
    if (n < 2 || n > 7 || !files_[n]) return nullptr;
    markUse(files_[n]->volume);
    return &*files_[n];
}

bool Ce140fDrive::isOpen(const Ce140fVolume* v, const std::string& name) const {
    return std::any_of(files_.begin(), files_.end(),
                       [&](const auto& f) { return f && f->volume == v && f->name == name; });
}

std::uint8_t Ce140fDrive::closeFile(int n) {
    if (n < 2 || n > 7 || !files_[static_cast<std::size_t>(n)]) return kOk;
    OpenFile f = std::move(*files_[static_cast<std::size_t>(n)]);
    files_[static_cast<std::size_t>(n)].reset();
    if (f.mode == OpenFile::Mode::Input || !f.dirty || !f.volume) return kOk;
    markUse(f.volume);
    // The CE-140F ends every file it wrote with 1A, an empty one too; the PC
    // never sends it.
    f.bytes.push_back(kEof);
    const VolumeError e = f.volume->write(f.name, f.bytes);
    if (e != VolumeError::None) {
        const std::uint8_t s = volumeStatus(e);
        if (log_) log_(whoOf(f.volume) + ": CLOSE " + shown(f.name) + ": " + meaning(s) + ".", s);
        return s;
    }
    return kOk;
}

void Ce140fDrive::closeAll() {
    for (int n = 2; n <= 7; ++n) closeFile(n);
}

// The next character of the text, CR LF as one CR; none at the 1A or at the
// end of a file without one, which is when EOF(n) becomes true.
std::optional<std::uint8_t> Ce140fDrive::nextChar(OpenFile& f) {
    if (f.position >= f.bytes.size() || f.bytes[f.position] == kEof) {
        f.ended = true;
        return std::nullopt;
    }
    const std::uint8_t c = f.bytes[f.position++];
    if (c == kCr && f.position < f.bytes.size() && f.bytes[f.position] == kLf) ++f.position;
    return c;
}

// INPUT# items, as a real CE-140F split the probe files: the rules of the
// PC-1600's own INPUT#. Leading spaces are skipped. A string ends at a comma
// or a line end and keeps its trailing spaces; a number ends at a space too.
// A string that starts with '"' runs to the next '"'; a '"' further in is
// text. Spaces after a number or a closing '"' and the comma or line end
// behind them are one delimiter; any other text there is the next item. An
// item has at most 80 characters, the rest is the next one. The end shows
// only when it is read: the character after a delimiter is looked at, so
// EOF(n) is true after the last item, but an empty file gives one empty item.
std::optional<std::vector<std::uint8_t>> Ce140fDrive::nextItem(OpenFile& f, bool number) {
    if (f.ended) return std::nullopt;
    auto nextNonBlank = [&] {
        auto c = nextChar(f);
        while (c && *c == ' ') c = nextChar(f);
        return c;
    };
    std::vector<std::uint8_t> item;
    auto c = nextNonBlank();
    bool quoted = !number && c && *c == '"';
    if (quoted) c = nextChar(f);
    auto ends = [&](std::uint8_t b) {
        return quoted ? b == '"' : b == ',' || b == kCr || b == kLf || (number && b == ' ');
    };
    while (c) {
        if (!ends(*c)) {
            item.push_back(*c);
            if (item.size() == kMaxItem) return item;
            c = nextChar(f);
        } else if (quoted || *c == ' ') {
            quoted = false;
            c = nextNonBlank();
            if (c && !ends(*c)) {
                --f.position;
                return item;
            }
        } else {
            const std::size_t next = f.position;
            nextChar(f);
            f.position = next;
            return item;
        }
    }
    return item;
}

// ── The frames ──────────────────────────────────────────────────────────

void Ce140fDrive::frame(std::uint8_t command, const std::vector<std::uint8_t>& p) {
    switch (command) {
    case 0x03: {   // OPEN name mode file (7B12)
        const std::string name = shortName(p, 0);
        const std::uint8_t mode = p[14], n = p[15];
        if (n < 2 || n > 7) return fail(kNotOpen, "OPEN #" + std::to_string(n));
        if (files_[n]) return fail(kAlreadyOpen, "OPEN #" + std::to_string(n));
        if (wildcard(name)) return fail(kBadName, "OPEN " + shown(name));
        Ce140fVolume* v = ready(letterOf(p[0]), "OPEN " + shown(name));
        if (!v) return;
        OpenFile f;
        f.name = name;
        f.volume = v;
        const auto entry = v->find(name);
        if (mode == 0x01) {   // INPUT
            if (!entry) return fail(kNotFound, "OPEN " + shown(name));
            VolumeError e = VolumeError::None;
            auto bytes = v->read(name, e);
            if (!bytes) return fail(volumeStatus(e), "OPEN " + shown(name));
            f.bytes = std::move(*bytes);
            f.mode = OpenFile::Mode::Input;
        } else {
            if (entry && entry->isProtected) return fail(kProtected, "OPEN " + shown(name));
            f.mode = mode == 0x03 ? OpenFile::Mode::Append : OpenFile::Mode::Output;
            if (f.mode == OpenFile::Mode::Append) {   // only to a file that is there (manual p.32)
                if (!entry) return fail(kNotFound, "OPEN " + shown(name));
                VolumeError e = VolumeError::None;
                auto bytes = v->read(name, e);
                if (!bytes) return fail(volumeStatus(e), "OPEN " + shown(name));
                f.bytes = std::move(*bytes);
                // Appended in place of the 1A that ends the text.
                if (const auto at = std::find(f.bytes.begin(), f.bytes.end(), kEof); at != f.bytes.end())
                    f.bytes.erase(at, f.bytes.end());
            }
            f.dirty = true;   // an OUTPUT file exists once it is closed, empty or not
        }
        files_[n] = std::move(f);
        return answer(kOk);
    }
    case 0x04: {   // CLOSE file / FF all (7C35, 7C67)
        std::uint8_t s = kOk;
        if (p[0] == 0xFF) {
            for (int n = 2; n <= 7; ++n)
                if (const std::uint8_t e = closeFile(n); e != kOk) s = e;
        } else {
            s = closeFile(p[0]);
        }
        expect_ = Expect::Nothing;
        return answer(s);
    }
    case 0x05: {   // FILES: the count (77F1)
        letter_ = static_cast<char>(p[0]);
        Ce140fVolume* v = ready(letterOf(p[0]), "FILES");
        if (!v) return;
        listed_volume_ = v;
        listing_ = v->list(shortName(p, 0));
        if (listing_.size() > kMaxListed) listing_.resize(kMaxListed);
        listed_ = -1;
        return answer(kOk, {static_cast<std::uint8_t>(listing_.size())});
    }
    case 0x06: case 0x07: {   // the next / the previous entry (79B4, 79B0)
        const int at = command == 0x06 ? listed_ + 1 : listed_ - 1;
        if (at < 0 || at >= static_cast<int>(listing_.size())) return fail(kNotFound, "FILES");
        markUse(listed_volume_);
        listed_ = at;
        const VolumeEntry& e = listing_[static_cast<std::size_t>(at)];
        std::vector<std::uint8_t> entry{static_cast<std::uint8_t>(letter_), ':'};
        for (int i = 0; i < 8; ++i) entry.push_back(static_cast<std::uint8_t>(e.name[static_cast<std::size_t>(i)]));
        entry.push_back('.');
        for (int i = 8; i < 11; ++i) entry.push_back(static_cast<std::uint8_t>(e.name[static_cast<std::size_t>(i)]));
        entry.push_back(e.isProtected ? 0x01 : 0x00);
        return answer(kOk, entry);
    }
    case 0x08: case 0x09: {   // INIT (7DB1), drive 01 X / 02 Y, then 09: never on a host folder
        if (command == 0x08) initLetter_ = letterOf(p[0]);
        Ce140fVolume* v = ready(initLetter_, "INIT", /*formatting=*/true);
        if (!v) return;
        const VolumeError e = v->format();
        if (e != VolumeError::None) return fail(volumeStatus(e), "INIT");
        return answer(kOk);
    }
    case 0x0A: {   // KILL (7D7A)
        const std::string name = shortName(p, 0);
        if (wildcard(name)) return fail(kBadName, "KILL " + shown(name));
        Ce140fVolume* v = ready(letterOf(p[0]), "KILL " + shown(name));
        if (!v) return;
        if (isOpen(v, name)) return fail(kFileOpen, "KILL " + shown(name));
        const VolumeError e = v->remove(name);
        if (e != VolumeError::None) return fail(volumeStatus(e), "KILL " + shown(name));
        return answer(kOk);
    }
    case 0x0B: {   // NAME old AS new (7C8C)
        const std::string from = shortName(p, 0), to = shortName(p, 14);
        if (wildcard(from) || wildcard(to)) return fail(kBadName, "NAME " + shown(from));
        Ce140fVolume* v = ready(letterOf(p[0]), "NAME " + shown(from));
        if (!v) return;
        if (isOpen(v, from) || isOpen(v, to)) return fail(kFileOpen, "NAME " + shown(from) + " AS " + shown(to));
        const VolumeError e = v->rename(from, to);
        if (e != VolumeError::None) return fail(volumeStatus(e), "NAME " + shown(from) + " AS " + shown(to));
        return answer(kOk);
    }
    case 0x0C: {   // SET name, "P" (00 01) or " " (FF FE) (7D15)
        const std::string pattern = shortName(p, 0);
        const bool protect = p[15] & 0x01;
        Ce140fVolume* v = ready(letterOf(p[0]), "SET " + shown(pattern));
        if (!v) return;
        const auto found = v->list(pattern);
        if (found.empty()) return fail(kNotFound, "SET " + shown(pattern));
        for (const VolumeEntry& e : found)   // none is changed when one is open
            if (isOpen(v, e.name)) return fail(kFileOpen, "SET " + shown(e.name));
        for (const VolumeEntry& e : found)
            if (const VolumeError r = v->setProtected(e.name, protect); r != VolumeError::None)
                return fail(volumeStatus(r), "SET " + shown(e.name));
        return answer(kOk);
    }
    case 0x0D: {   // COPY src TO dst (7A05), both with wildcards (manual p.18)
        const std::string from = shortName(p, 0), to = shortName(p, 14);
        Ce140fVolume* src = ready(letterOf(p[0]), "COPY " + shown(from));
        if (!src) return;
        std::vector<std::string> names{from};
        if (wildcard(from)) {
            names.clear();
            for (const VolumeEntry& e : src->list(from)) names.push_back(e.name);
            if (names.empty()) return fail(kNotFound, "COPY " + shown(from));
        }
        Ce140fVolume* dst = volumeFor(letterOf(p[14]));
        // One letter, or two drives with their disks: at once. Another letter
        // on the same disk: the other disk. The PC asks for it once and sends
        // FF when it is in; all copies go to the volume in then.
        const bool atOnce = p[0] == p[14] || (dst && dst != src);
        if (atOnce && dst != src && !(dst = ready(letterOf(p[14]), "COPY to " + shown(to)))) return;
        copies_.clear();
        for (const std::string& name : names) {
            VolumeError e = VolumeError::None;
            auto bytes = src->read(name, e);
            if (!bytes) return fail(volumeStatus(e), "COPY " + shown(name));
            const std::string target = targetName(name, to);
            if (!atOnce) {
                copies_.push_back({target, std::move(*bytes)});
                continue;
            }
            e = dst->write(target, *bytes);
            if (e != VolumeError::None) return fail(volumeStatus(e), "COPY to " + shown(target));
        }
        if (atOnce) return answer(kOk);
        copyLetter_ = letterOf(p[14]);
        expect_ = Expect::DiskChange;
        status_ = kChangeDisk;
        wire_.send({kChangeDisk});
        return;
    }
    case 0x0E: {   // open for LOAD, MERGE, CHAIN, LOAD M: type, size (6EA4, 7524)
        const std::string name = shortName(p, 0);
        Ce140fVolume* v = ready(letterOf(p[0]), "LOAD " + shown(name));
        if (!v) return;
        const auto entry = wildcard(name) ? std::nullopt : v->find(name);
        if (!entry) return fail(kNotFound, "LOAD " + shown(name));
        VolumeError e = VolumeError::None;
        auto bytes = v->read(name, e);
        if (!bytes) return fail(volumeStatus(e), "LOAD " + shown(name));
        loading_ = !bytes->empty() && (*bytes)[0] == 0xFF ? std::move(*bytes) : asText(*bytes);
        loadPos_ = 0;
        loadVolume_ = v;
        std::vector<std::uint8_t> reply{static_cast<std::uint8_t>(entry->isProtected ? 0x21 : 0x20)};
        const auto size = threeBytes(loading_.size());
        reply.insert(reply.end(), size.begin(), size.end());
        return answer(kOk, reply);
    }
    case 0x17: {   // one byte (6EF5, 723B)
        markUse(loadVolume_);
        const std::uint8_t b = loadPos_ < loading_.size() ? loading_[loadPos_++] : kEof;
        return answer(kOk, {b});
    }
    case 0x0F: {   // the rest of a binary file, in blocks of 256 from here (7026, 75D9)
        markUse(loadVolume_);
        std::vector<std::uint8_t> out{kOk};
        std::uint8_t sum = kOk;
        std::size_t inBlock = 0;
        for (; loadPos_ < loading_.size(); ++loadPos_) {
            out.push_back(loading_[loadPos_]);
            sum = static_cast<std::uint8_t>(sum + loading_[loadPos_]);
            if (++inBlock == kBlock || loadPos_ + 1 == loading_.size()) {
                out.push_back(sum);
                sum = 0;
                inBlock = 0;
            }
        }
        out.push_back(kOk);   // the closing status
        status_ = kOk;
        wire_.send(out);
        return;
    }
    case 0x12: {   // one text line, to CR or 1A (6F41)
        markUse(loadVolume_);
        std::vector<std::uint8_t> line;
        while (loadPos_ < loading_.size()) {
            const std::uint8_t c = loading_[loadPos_++];
            line.push_back(c);
            if (c == kCr || c == kEof) break;
        }
        if (line.empty() || (line.back() != kCr && line.back() != kEof)) line.push_back(kEof);
        return answer(kOk, line, true);
    }
    case 0x10: {   // create for SAVE, SAVE M, SAVE ,A (72EF, 76CF)
        const std::string name = shortName(p, 0);
        if (wildcard(name)) return fail(kBadName, "SAVE " + shown(name));
        Ce140fVolume* v = ready(letterOf(p[0]), "SAVE " + shown(name));
        if (!v) return;
        if (const auto e = v->find(name); e && e->isProtected) return fail(kProtected, "SAVE " + shown(name));
        saveVolume_ = v;
        saveName_ = name;
        saving_.clear();
        block_.clear();
        saveSize_ = 0;
        return answer(kOk);
    }
    case 0x11: {   // the size of SAVE / SAVE M; the data frames follow (7350, 76E7)
        if (saveName_.empty()) return fail(kNotOpen, "SAVE");
        saveSize_ = static_cast<std::size_t>(p[1] | (p[2] << 8) | (p[3] << 16));
        saving_.clear();
        block_.clear();
        answer(kOk);
        if (saveSize_ == 0) {
            const VolumeError e = writeSave();
            if (e != VolumeError::None && log_) log_(whoOf(saveVolume_) + ": SAVE " + shown(saveName_) + ": " + meaning(volumeStatus(e)) + ".", volumeStatus(e));
            return;
        }
        expect_ = Expect::SaveData;
        return;
    }
    case 0x15: {   // PRINT#: a data frame follows (67FA)
        OpenFile* f = openFile(p[0]);
        if (!f) return fail(kNotOpen, "PRINT #" + std::to_string(p[0]));
        if (f->mode == OpenFile::Mode::Input) return fail(kWrongMode, "PRINT #" + std::to_string(p[0]));
        printTo_ = p[0];
        block_.clear();
        sumNext_ = false;
        answer(kOk);
        expect_ = Expect::TextData;
        return;
    }
    case 0x16: {   // SAVE ,A: one line follows (7490)
        if (saveName_.empty()) return fail(kNotOpen, "SAVE");
        block_.clear();
        sumNext_ = false;
        answer(kOk);
        expect_ = Expect::TextData;
        return;
    }
    case 0x13: case 0x14: case 0x1F: case 0x20: {   // INPUT#, INPUT# A(*) (6DE5, 6CF2)
        OpenFile* f = openFile(p[0]);
        const std::string what = "INPUT #" + std::to_string(p[0]);
        if (!f) return fail(kNotOpen, what);
        if (f->mode != OpenFile::Mode::Input) return fail(kWrongMode, what);
        const bool number = command == 0x14 || command == 0x20;
        auto item = nextItem(*f, number);
        if (!item) return fail(kPastEnd, what);
        item->push_back(0x00);
        answer(kOk, *item, true);
        if (command == 0x1F || command == 0x20) {
            inputFrom_ = p[0];
            inputCommand_ = command;
            expect_ = Expect::Continue;
        }
        return;
    }
    case 0x1A: {   // EOF (7E05): 01 at the end
        OpenFile* f = openFile(p[0]);
        if (!f) return fail(kNotOpen, "EOF(" + std::to_string(p[0]) + ")");
        return answer(f->mode == OpenFile::Mode::Input && f->ended ? kEndOfFile : kOk);
    }
    case 0x1B: {   // LOF (7E6B): the size in bytes
        OpenFile* f = openFile(p[0]);
        if (!f) return fail(kNotOpen, "LOF " + std::to_string(p[0]));
        return answer(kOk, threeBytes(f->bytes.size()));
    }
    case 0x1C: {   // LOC (7E2F): records of 256 read or written
        OpenFile* f = openFile(p[0]);
        if (!f) return fail(kNotOpen, "LOC " + std::to_string(p[0]));
        const std::size_t done = f->mode == OpenFile::Mode::Input ? f->position : f->bytes.size();
        const std::size_t records = std::min<std::size_t>(done / kBlock, 0xFFFF);
        return answer(kOk, {static_cast<std::uint8_t>(records), static_cast<std::uint8_t>(records >> 8)});
    }
    case 0x1D: {   // DSKF (7E63), drive 01 X / 02 Y: the free bytes
        Ce140fVolume* v = ready(letterOf(p[0]), "DSKF");
        if (!v) return;
        return answer(kOk, threeBytes(v->freeBytes()));
    }
    default:
        return fail(kUnknownCommand, "command " + std::to_string(command));
    }
}

// A data frame of PRINT# or SAVE ,A has come with its sum.
void Ce140fDrive::textEnded() {
    if (command_ == 0x15) {
        OpenFile* f = openFile(static_cast<std::uint8_t>(printTo_));
        if (!f) return fail(kNotOpen, "PRINT #" + std::to_string(printTo_));
        f->bytes.insert(f->bytes.end(), block_.begin(), block_.end() - 1);   // without the 00
        f->dirty = true;
        block_.clear();
        return answer(kOk);
    }
    // SAVE ,A: a line, or the 1A that ends the file.
    saving_.insert(saving_.end(), block_.begin(), block_.end());
    const bool last = block_.size() == 1 && block_[0] == kEof;
    block_.clear();
    if (last) {
        markUse(saveVolume_);
        const VolumeError e = writeSave();
        saveName_.clear();
        if (e != VolumeError::None) return fail(volumeStatus(e), "SAVE");
    }
    return answer(kOk);
}

} // namespace c1403
