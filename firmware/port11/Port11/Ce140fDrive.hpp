#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Port11/Ce140fVolume.hpp"
#include "Port11/Ce140fWire.hpp"

// The CE-140F as the PC-1403 ROM drives it (bank 0A; PC-1403-Ref
// Shared/11-Pin-Port.md, CE-140F frames): the frames after select 41, the
// six open files #2-#7, the directory listing of FILES, LOAD and SAVE as the
// ROM sends them, kept byte for byte on a volume. It is not a model of the
// drive's own mechanics or disk format. It gets the select codes and bytes as
// the wire's link and sends by the function it is given, so wire and drive
// can also run apart, with a queue between them.
//
// Two drives, X: and Y:, each with its volume and the name its log lines
// give (the host drive alone: X:; with the CE-140F: Y:). setDrives() says how
// many there are. One, as the real CE-140F: Y: is the disk in X:, and a COPY
// between the letters asks for the other disk (status FF, the PC's "INSERT
// DISK INTO d:") and writes the copy into whatever volume is in when the PC
// sends FF. Two: each letter has its own disk or none, and it copies at once.
// Statuses: 00 done; 01 end of file for EOF(n); FF only for the disk change;
// 10-20 an error, each with its meaning (Status), which the PC shows as
// ERROR 8 and the drive's log line names. On an error the ROM stops at the
// status, so nothing follows it.
// Files are stored and loaded byte for byte, nothing is converted: a text
// with bare LFs as line ends does not load (the ROM drops LF and ends a line
// at CR). The end of a file without a final 1A reads as 1A. INPUT# items are
// split here (nextItem): the ROM takes each item whole.
// No file is held whole: it goes between the volume and the wire in pieces.

namespace c1403 {

class Ce140fDrive final : public Ce140fWire::Link {
public:
    // The drive's errors (the ROM maps all of them to ERROR 8).
    enum Status : std::uint8_t {
        kOk = 0x00,
        kEndOfFile = 0x01,
        kChangeDisk = 0xFF,
        kNotFound = 0x10,
        kExists = 0x11,
        kProtected = 0x12,
        kDiskFull = 0x13,
        kWriteProtected = 0x14,
        kNoDisk = 0x15,
        kNotOpen = 0x16,
        kBadName = 0x17,
        kBadSum = 0x18,
        kUnknownCommand = 0x19,
        kRefused = 0x1A,     // INIT on a host folder
        kAlreadyOpen = 0x1B,
        kWrongMode = 0x1C,   // e.g. PRINT# to a file open for INPUT
        kIoError = 0x1D,
        kPastEnd = 0x1E,     // INPUT# after the last item
        kNotFormatted = 0x1F,
        kFileOpen = 0x20,    // KILL, NAME, SET of a file that is open
    };
    static constexpr int kX = 0, kY = 1;
    // `send`: queues bytes for the computer (Ce140fWire::send).
    // `log`: one line per thing worth telling (an error, a refused INIT).
    // `who` names the drive in its log lines ("Host drive", "CE-140F").
    explicit Ce140fDrive(std::function<void(const std::vector<std::uint8_t>&)> send,
                         std::function<void(const std::string&, std::uint8_t status)> log = {},
                         std::string who = "Host drive");

    // How many drives there are, 1 or 2 (above).
    void setDrives(int count) { drives_ = count; }
    // X:'s volume (the host drive's folder); null: none (every command
    // answers kNoDisk). Open files on the old volume are written out first.
    void insert(std::unique_ptr<Ce140fVolume> v) { insert(kX, std::move(v)); }
    // `who`: the drive the letter's log lines name; empty: kept.
    void insert(int letter, std::unique_ptr<Ce140fVolume> v, std::string who = {});
    Ce140fVolume* volume(int letter = kX) { return volumes_[static_cast<std::size_t>(letter)].get(); }
    // The medium in `letter`'s drive changes (a disk in, out, turned): its
    // open files are written to it first and then forgotten.
    void mediumChanging(int letter);
    // How many times the drive of `letter` worked on its disk (a frame, a
    // block): its lamp (MediaPlace::activity).
    std::uint64_t uses(int letter) const { return uses_[static_cast<std::size_t>(letter)]; }

    // Ce140fWire::Link.
    void selected(std::uint8_t code) override;
    void received(std::uint8_t byte) override;
    void drained() override;

    // The meaning of a status, for the log ("file not found").
    static const char* meaning(std::uint8_t status);

private:
    // A file being read, a piece of it in memory.
    struct Reading {
        std::unique_ptr<VolumeReader> file;   // null: reads as an empty one
        std::uint32_t position = 0;
        bool failed = false;                  // a piece could not be read

        std::uint32_t size() const { return file ? file->size() : 0; }
        // The byte at `offset`; none past the end, or when it failed.
        std::optional<std::uint8_t> at(std::uint32_t offset);
        // The byte at `position`, and on to the next.
        std::optional<std::uint8_t> next();

    private:
        std::vector<std::uint8_t> piece_;
        std::uint32_t pieceAt_ = 0;
    };
    struct OpenFile {
        enum class Mode { Input, Output, Append } mode = Mode::Input;
        Ce140fVolume* volume = nullptr;   // where it was opened, where CLOSE writes it
        std::string name;                 // 11 characters
        Reading in;                       // Input
        std::unique_ptr<VolumeWriter> out;   // Output, Append
        bool ended = false;               // INPUT# has come to the 1A: EOF(n)
    };

    // What the bytes from the computer are now.
    enum class Expect {
        Command,     // a frame: its command byte
        Parameters,  // the command's parameters and the sum
        SaveData,    // a block of SAVE / SAVE M data and its sum
        TextData,    // a data frame of PRINT# or SAVE ,A: text up to its end, then the sum
        DiskChange,  // COPY: the raw FF after the PC's prompt
        Continue,    // INPUT# A(*): the raw FF (another element) or 00 (stop)
        Nothing,     // a frame that wants nothing more
    };

    void frame(std::uint8_t command, const std::vector<std::uint8_t>& params);
    void textEnded();
    // The status alone, or with data and their sum (the sum from the status on).
    void answer(std::uint8_t status);
    // The status, the data and their sum; `closing` adds the status once more
    // (a reply the ROM reads to its end, as INPUT# and a text line).
    void answer(std::uint8_t status, const std::vector<std::uint8_t>& data, bool closing = false);
    void fail(std::uint8_t status, const std::string& what);
    void tell(const Ce140fVolume* v, std::uint8_t status, const std::string& what);
    // The next INPUT# item of the file: kOk, kPastEnd or kIoError, which
    // leaves the file where it was.
    static std::uint8_t readItem(OpenFile& f, bool number, std::vector<std::uint8_t>& item);
    static std::optional<std::vector<std::uint8_t>> nextItem(OpenFile& f, bool number);
    static std::optional<std::uint8_t> nextChar(OpenFile& f);
    OpenFile* openFile(std::uint8_t n);
    // The file of that name on `v` is open under some number.
    bool isOpen(const Ce140fVolume* v, const std::string& name) const;
    void closeAll();
    std::uint8_t closeFile(int n);
    static std::uint8_t volumeStatus(VolumeError e);
    // The file of SAVE is complete.
    VolumeError commitSave();
    // Queues the next block of 0F, after the last one the closing status.
    void sendBlock();
    // Writes a copy of the file to the volume.
    static VolumeError copy(VolumeReader& from, Ce140fVolume& to, const std::string& name);
    // The volume of a letter (Y: of one drive: X:'s), marked in use for its lamp.
    Ce140fVolume* volumeFor(int letter);
    // The volume, or a failed frame: no disk, or a side not formatted.
    Ce140fVolume* ready(int letter, const std::string& what, bool formatting = false);
    static int letterOf(std::uint8_t b) { return b == 'Y' || b == 'y' || b == 0x02 ? kY : kX; }
    void markUse(const Ce140fVolume* v);
    // The name in the log lines of a volume's letter (none: X:'s).
    const std::string& whoOf(const Ce140fVolume* v) const;

    std::function<void(const std::vector<std::uint8_t>&)> send_;
    std::function<void(const std::string&, std::uint8_t status)> log_;   // a line and the status it tells
    std::array<std::string, 2> who_;
    const Ce140fVolume* lastVolume_ = nullptr;   // the last one a command asked for: its errors' drive
    std::array<std::unique_ptr<Ce140fVolume>, 2> volumes_;   // before the files, which write to them
    int drives_ = 1;
    std::array<std::uint64_t, 2> uses_{};
    std::array<std::optional<OpenFile>, 8> files_;   // #2-#7 used

    Expect expect_ = Expect::Nothing;
    std::uint8_t command_ = 0;
    std::vector<std::uint8_t> params_;
    std::size_t paramCount_ = 0;
    std::uint8_t sum_ = 0;
    std::uint8_t status_ = 0;     // the last status: a data frame's sum starts with it
    bool sumNext_ = false;        // a text frame ended: its sum comes next
    char letter_ = 'X';           // of the last FILES

    // FILES: the listing of 05 and the entry shown (06 next, 07 back).
    Ce140fVolume* listed_volume_ = nullptr;
    std::vector<VolumeEntry> listing_;
    int listed_ = -1;
    // LOAD (0E, 17, 0F, 12): the file being read.
    Ce140fVolume* loadVolume_ = nullptr;
    Reading loading_;
    bool sendingBlocks_ = false;    // 0F: the next block when the wire is drained
    // SAVE (10, 11, 16, data frames): the file being written.
    Ce140fVolume* saveVolume_ = nullptr;
    std::string saveName_;
    std::unique_ptr<VolumeWriter> saving_;
    std::size_t saveSize_ = 0;      // binary: header + data, from 11
    std::size_t saved_ = 0;         // binary: what has come of it
    std::vector<std::uint8_t> block_;
    // PRINT# (15 + data frame): the file it goes to.
    int printTo_ = 0;
    // COPY between letters: the files while the PC asks for the other disk.
    struct Copy {
        std::string to;
        std::unique_ptr<VolumeReader> from;
    };
    std::vector<Copy> copies_;
    int copyLetter_ = kX;
    int initLetter_ = kX;
    // INPUT# A(*): the file read from.
    int inputFrom_ = 0;
    std::uint8_t inputCommand_ = 0;
};

} // namespace c1403
