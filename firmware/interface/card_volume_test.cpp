// The card as a disk, on a FAT file system in memory: its files, and what stays readable when
// they change. FF_USE_MKFS=1 is needed, to format it.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include "Port11/Ce140fDrive.hpp"
#include "card_volume.hpp"
#include "diskio.h"

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using Bytes = std::vector<std::uint8_t>;
using Error = c1403::VolumeError;
using c1403::NewFile;

namespace {
constexpr UINT kBlock = 512, kBlocks = 80'000;   // 40 MB
Bytes card(kBlock * kBlocks);
bool cardIn = true;
int writesLeft = -1;   // then the power is gone; -1: it stays
}

extern "C" {
DSTATUS disk_status(BYTE) { return cardIn ? 0 : STA_NOINIT; }
DSTATUS disk_initialize(BYTE) { return disk_status(0); }
DRESULT disk_read(BYTE, BYTE* to, LBA_t at, UINT n) {
    if (!cardIn) return RES_NOTRDY;
    std::memcpy(to, &card[at * kBlock], n * kBlock);
    return RES_OK;
}
DRESULT disk_write(BYTE, const BYTE* from, LBA_t at, UINT n) {
    if (!cardIn) return RES_NOTRDY;
    for (; n; --n, ++at, from += kBlock) {
        if (writesLeft == 0) return RES_ERROR;
        if (writesLeft > 0) --writesLeft;
        std::memcpy(&card[at * kBlock], from, kBlock);
    }
    return RES_OK;
}
DRESULT disk_ioctl(BYTE, BYTE what, void* to) {
    if (what == GET_SECTOR_COUNT) *static_cast<LBA_t*>(to) = kBlocks;
    if (what == GET_BLOCK_SIZE) *static_cast<DWORD*>(to) = 1;
    return RES_OK;
}
}

static Bytes pattern(std::size_t n, unsigned seed) {
    Bytes b(n);
    for (std::size_t i = 0; i < n; ++i) b[i] = static_cast<std::uint8_t>(i * 7 + i / 256 + seed);
    return b;
}
static void put(const char* path, const Bytes& b) {
    FIL f;
    UINT n;
    CHECK(f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK && f_write(&f, b.data(), static_cast<UINT>(b.size()), &n) == FR_OK);
    CHECK(f_close(&f) == FR_OK);
}
static Bytes all(c1403::VolumeReader& r) {
    Bytes b(r.size());
    if (!b.empty()) CHECK(r.read(0, b.data(), b.size()) == Error::None);
    return b;
}
static Bytes get(CardVolume& v, const char* name) {
    Error e;
    const auto r = v.open(name, e);
    CHECK(r);
    return all(*r);
}
static Error save(CardVolume& v, const char* name, const Bytes& b, std::uint32_t keep = 0) {
    Error e;
    const auto w = v.create(name, NewFile::Complete, keep, e);
    if (!w) return e;
    for (std::size_t at = 0; at < b.size(); at += 256)
        if ((e = w->write(&b[at], std::min<std::size_t>(256, b.size() - at))) != Error::None) return e;
    CHECK(w->size() == keep + b.size());
    return w->commit();
}
static std::string names(CardVolume& v, const char* pattern = "???????????") {
    Error e;
    std::string out;
    for (const auto& f : v.list(pattern, e)) out += f.name + (f.isProtected ? "P|" : "|");
    CHECK(e == Error::None);
    return out;
}
static int filesOnCard() {
    DIR d;
    FILINFO i;
    int n = 0;
    CHECK(f_opendir(&d, "") == FR_OK);
    while (f_readdir(&d, &i) == FR_OK && i.fname[0]) ++n;
    return n;
}
static void format() {
    static BYTE work[4096];
    const MKFS_PARM how = {FM_ANY, 0, 0, 0, 0};
    std::fill(card.begin(), card.end(), 0);
    CHECK(f_mkfs("", &how, work, sizeof work) == FR_OK);
}

int main() {
    {   // No FAT file system.
        CardVolume v;
        CHECK(!v.formatted());
    }
    format();
    Error e;
    {   // Only names the Sharp can have; sorted, wildcards, the attribute.
        CardVolume v;
        CHECK(v.formatted() && names(v).empty() && v.freeBytes() == 0xFFFFFF);
        for (const char* n : {"zeta.bas", "A", "HELLO.BAS", "long-name-here.bas", "A.B.C", "._HELLO.BAS", "WITH SP.BAS", "X.TEXT", ".hid"}) put(n, {1});
        put("HIDDEN.BAS", {1});
        CHECK(f_chmod("HIDDEN.BAS", AM_HID, AM_HID) == FR_OK && f_mkdir("FOLDER") == FR_OK);
        CHECK(names(v) == "A          |HELLO   BAS|ZETA    BAS|" && names(v, "????????BAS") == "HELLO   BAS|ZETA    BAS|");
        CHECK(v.setProtected("ZETA    BAS", true) == Error::None && names(v, "Z??????????") == "ZETA    BASP|");
        CHECK(v.open("ZETA    BAS", e)->isProtected() && save(v, "ZETA    BAS", {2}) == Error::Protected);
        CHECK(v.remove("ZETA    BAS") == Error::Protected && v.rename("ZETA    BAS", "Y          ") == Error::Protected);
        CHECK(v.setProtected("ZETA    BAS", false) == Error::None && v.remove("ZETA    BAS") == Error::None);
        CHECK(v.remove("ZETA    BAS") == Error::NotFound && !v.open("FOLDER     ", e) && e == Error::NotFound);
        CHECK(v.rename("A          ", "HELLO   BAS") == Error::Exists && v.rename("A          ", "B          ") == Error::None);
        CHECK(!v.open("A/B        ", e) && e == Error::BadName && save(v, "A B     BAS", {1}) == Error::BadName);
        CHECK(v.rename("B          ", "B:         ") == Error::BadName);
    }
    format();
    {   // More files than FILES can show: the first 255 by name.
        CardVolume v;
        for (int i = 299; i >= 0; --i) {
            char n[20];
            std::snprintf(n, sizeof n, "F%03d.BAS", i);
            put(n, {1});
        }
        const auto list = v.list("???????????", e);
        CHECK(list.size() == 255 && list[0].name == "F000    BAS" && list[254].name == "F254    BAS");
    }
    format();
    {   // Saved, replaced, appended to; an unfinished one leaves nothing.
        CardVolume v;
        const Bytes one = pattern(20'000, 1), two = pattern(9'000, 2);
        CHECK(save(v, "T       BAS", one) == Error::None && get(v, "T       BAS") == one);
        { const auto w = v.create("T       BAS", NewFile::Complete, 0, e); CHECK(w->write(two.data(), 100) == Error::None); }
        CHECK(get(v, "T       BAS") == one && filesOnCard() == 1);
        CHECK(save(v, "T       BAS", two) == Error::None && get(v, "T       BAS") == two);
        CHECK(save(v, "T       BAS", one, 1'000) == Error::None);
        Bytes both(two.begin(), two.begin() + 1'000);
        both.insert(both.end(), one.begin(), one.end());
        CHECK(get(v, "T       BAS") == both && save(v, "NEW     BAS", one, 5) == Error::NotFound);
        CHECK(save(v, "EMPTY   TXT", {}) == Error::None && get(v, "EMPTY   TXT").empty() && filesOnCard() == 2);
    }
    {   // A file stays readable as it was, though a new one takes its name, twice.
        CardVolume v;
        const Bytes old = get(v, "T       BAS"), next = pattern(30'000, 5);
        auto a = v.open("T       BAS", e), b = v.open("T       BAS", e);
        CHECK(save(v, "T       BAS", next) == Error::None && filesOnCard() == 3);
        auto c = v.open("T       BAS", e);
        CHECK(save(v, "T       BAS", {7}) == Error::None && save(v, "U       BAS", next) == Error::None);
        CHECK(all(*a) == old && all(*b) == old && all(*c) == next && get(v, "T       BAS") == Bytes{7});
        a.reset();
        CHECK(all(*b) == old && names(v) == "EMPTY   TXT|T       BAS|U       BAS|");
        b.reset();
        c.reset();
        CHECK(filesOnCard() == 3);
    }
    {   // No more files open at once than there is memory for.
        CardVolume v;
        std::vector<std::unique_ptr<c1403::VolumeReader>> open;
        while (auto f = v.open("U       BAS", e)) open.push_back(std::move(f));
        CHECK(open.size() == CardVolume::kMaxOpen && e == Error::Io);
        open.pop_back();
        CHECK(v.open("U       BAS", e));
    }
    {   // Another card: what is open on the first fails, and leaves the second alone.
        auto v = std::make_unique<CardVolume>();
        const auto r = v->open("U       BAS", e);
        auto w = v->create("W       BAS", NewFile::Data, 0, e);
        cardIn = false;
        v.reset();
        cardIn = true;
        CardVolume second;
        const Bytes before = card;
        std::uint8_t b;
        CHECK(r->read(0, &b, 1) == Error::Io && w->write(&b, 1) == Error::Io && w->commit() == Error::Io);
        w.reset();
        CHECK(card == before);
        CHECK(filesOnCard() == 3);   // the new file never got there
    }
    {   // The card is full: the old file stays.
        CardVolume v;
        put("FILL.TMP", Bytes(kBlock * (kBlocks - 1'500)));
        const Bytes old = get(v, "U       BAS");
        CHECK(save(v, "U       BAS", pattern(2'000'000, 9)) == Error::DiskFull && get(v, "U       BAS") == old);
        CHECK(f_unlink("FILL.TMP") == FR_OK && filesOnCard() == 3);
    }
    {   // The power goes at any moment of a SAVE: the old or the new content is on the card, whole.
        const Bytes start = card, next = pattern(3'000, 3);
        CardVolume first;
        const Bytes old = get(first, "U       BAS");
        int cut = 0;
        std::map<std::string, int> seen;
        for (bool done = false; !done; ++cut) {
            card = start;
            { CardVolume v; writesLeft = cut; done = save(v, "U       BAS", next) == Error::None; }
            writesLeft = -1;
            CardVolume v;
            CHECK(v.formatted() && get(v, "T       BAS") == Bytes{7});
            DIR d;
            FILINFO i;
            std::string where;
            CHECK(f_opendir(&d, "") == FR_OK);
            while (f_readdir(&d, &i) == FR_OK && i.fname[0]) {
                FIL f;
                UINT n = 0;
                CHECK(f_open(&f, i.fname, FA_READ) == FR_OK);
                Bytes b(f_size(&f));
                const bool readable = f_read(&f, b.data(), static_cast<UINT>(b.size()), &n) == FR_OK;
                f_close(&f);
                if (readable && (b == old || b == next)) where += std::string(i.fname) + (b == old ? " old, " : " new, ");
            }
            if (where.empty()) std::printf("lost after %d writes\n", cut);
            CHECK(!where.empty());
            ++seen[where];
        }
        for (const auto& [w, n] : seen) std::printf("power lost, %d times: %s\n", n, w.c_str());
    }
    std::puts("card volume ok");
}
