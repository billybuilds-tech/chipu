// Drives, what they report about their own health, and the volumes on them.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct Volume {
    std::string name, fileSystem;  // "C:", "NTFS"
    uint64_t total, free;
};

struct DriveHealth {
    std::string verdict;  // "Healthy", "Warning" or "Unhealthy"; "" when Windows does not know
    double celsius, warningCelsius;  // 0 when the drive does not report it
    // From the health log of an NVMe drive.
    bool hasLog;
    int lifeUsed;  // percent; may pass 100
    uint64_t hours, starts, unsafeStops, bytesRead, bytesWritten;
};

struct Drive {
    int number;  // as in \\.\PhysicalDrive0
    std::string model, firmware, bus;
    bool ssd, hardDisk;  // both false when Windows cannot tell, as with many USB sticks
    uint64_t bytes;
    std::vector<Volume> volumes;

    std::string kind() const;  // "NVMe SSD", "SATA hard disk"
    double usedFraction() const;
};

std::vector<Drive> readDrives();
DriveHealth readDriveHealth(const Drive& drive);
std::vector<Volume> readVolumes(int driveNumber);

std::string driveBytes(uint64_t bytes);  // "512 GB", "5.1 TB", as drive makers count
bool decodeNvmeLog(const uint8_t* log, size_t size, DriveHealth* out);
