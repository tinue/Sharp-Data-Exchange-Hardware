#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// What the CE-140F keeps its files on: a folder on the computer, a side of
// the disk in a drive, or, in an interface for real Sharps, a program on the
// other end of a cable. Names are the 11-character short form "NAMEXXXXEXT"
// ("NAME    EXT", upper case, space-padded; '?' matches any character in a
// pattern). Files are read and written in pieces, so that a drive with little
// memory never holds one whole; a volume that does hold them whole derives
// from WholeFileVolume.

namespace c1403 {

// Why a volume call failed; the drive turns each into a status of its own.
enum class VolumeError {
    None,
    NotFound,
    Exists,
    Protected,        // the file's P
    WriteProtected,   // the medium's
    DiskFull,
    BadName,          // a name the volume cannot keep
    Refused,          // not done here (INIT on a host folder)
    NotFormatted,     // a disk side without Sharp's FAT
    Io,
};

struct VolumeEntry {
    std::string name;   // 11 characters
    bool isProtected = false;
    std::uint64_t size = 0;
};

// A file open for reading: as it was when it was opened. It stays readable
// when its volume changes the file or is gone (COPY with a change of disks).
class VolumeReader {
public:
    virtual ~VolumeReader() = default;
    virtual std::uint32_t size() const = 0;
    virtual bool isProtected() const = 0;
    // The `n` bytes from `at` on, all of them inside the file.
    virtual VolumeError read(std::uint32_t at, std::uint8_t* to, std::size_t n) = 0;
};

// A file being written. The volume has it, in place of an old one of that
// name, only after commit(); without it nothing has changed. It does not
// outlive its volume.
class VolumeWriter {
public:
    virtual ~VolumeWriter() = default;
    virtual std::uint32_t size() const = 0;
    // Adds bytes at the end.
    virtual VolumeError write(const std::uint8_t* bytes, std::size_t n) = 0;
    // The last call, whatever it returns.
    virtual VolumeError commit() = 0;
};

// What a new file is: a data file grows while it is open, and what it has is
// worth keeping; any other is of use only when it is complete.
enum class NewFile { Complete, Data };

class Ce140fVolume {
public:
    virtual ~Ce140fVolume() = default;
    // A medium is in (a floppy drive may be empty).
    virtual bool present() const { return true; }
    // Its files can be reached (a disk side with Sharp's FAT; a folder always).
    virtual bool formatted() { return true; }
    // The files matching `pattern`, sorted by name; `why` when they could not
    // be listed.
    virtual std::vector<VolumeEntry> list(const std::string& pattern, VolumeError& why) = 0;
    // Opens the file of that name (no wildcards); null: `why`.
    virtual std::unique_ptr<VolumeReader> open(const std::string& name, VolumeError& why) = 0;
    // Starts a file that is to replace one of that name, with the first
    // `keep` bytes of the old one (APPEND). A protected one is refused here.
    virtual std::unique_ptr<VolumeWriter> create(const std::string& name, NewFile kind, std::uint32_t keep,
                                                 VolumeError& why) = 0;
    virtual VolumeError remove(const std::string& name) = 0;
    virtual VolumeError rename(const std::string& from, const std::string& to) = 0;
    virtual VolumeError setProtected(const std::string& name, bool on) = 0;
    virtual std::uint64_t freeBytes() = 0;
    // Empties the medium (INIT); a host folder refuses it.
    virtual VolumeError format() = 0;
    // Where the files are, for the log.
    virtual std::string where() const = 0;
};

} // namespace c1403
