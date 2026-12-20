#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// What the CE-140F keeps its files on: a folder on the computer
// (HostFolderVolume) or a side of the disk in a drive (FloppySideVolume). Names are the 11-character
// short form "NAMEXXXXEXT" ("NAME    EXT", upper case, space-padded; '?'
// matches any character in a pattern). Files are read and written whole.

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

class Ce140fVolume {
public:
    virtual ~Ce140fVolume() = default;
    // A medium is in (a floppy drive may be empty).
    virtual bool present() const { return true; }
    // Its files can be reached (a disk side with Sharp's FAT; a folder always).
    virtual bool formatted() { return true; }
    // The files matching `pattern`, sorted by name.
    virtual std::vector<VolumeEntry> list(const std::string& pattern) = 0;
    // The file of that name (no wildcards), if there is one.
    std::optional<VolumeEntry> find(const std::string& name) {
        auto found = list(name);
        if (found.empty()) return std::nullopt;
        return std::move(found.front());
    }
    virtual std::optional<std::vector<std::uint8_t>> read(const std::string& name, VolumeError& why) = 0;
    // Creates or replaces the file; a protected one is refused.
    virtual VolumeError write(const std::string& name, const std::vector<std::uint8_t>& bytes) = 0;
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
