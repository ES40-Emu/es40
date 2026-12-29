/* ES40 emulator.
 * Copyright (C) 2026 by gdwnldsKSC
 * Copyright (C) 2025 by Kisara Development LLC.
 * All rights reserved.
 *
 * WWW    : https://github.com/ES40-Emu/es40
 *
 * SPDX-License-Identifier: BSD-1-Clause
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS AND CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef ES40_SNAPSHOT_FILE_H
#define ES40_SNAPSHOT_FILE_H

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#if defined(_WIN32)
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

#if defined(_WIN32)
// Keep the same file exclusively open from validation through startup. Closing
// on any error leaves it in place. Never reopen or delete a path after restore.
class CResumeFile
{
public:
  explicit CResumeFile(const char* configuration)
    : path_(std::string(configuration) + ".suspend")
  {
    HANDLE handle = CreateFileA(path_.c_str(), GENERIC_READ | DELETE, 0, nullptr,
      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
      const DWORD error = GetLastError();
      FAILURE(Runtime, "Cannot open saved session " + path_ +
        " exclusively (Windows error " + std::to_string(error) + ")");
    }

    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
        info.nNumberOfLinks != 1)
    {
      CloseHandle(handle);
      FAILURE(Runtime, "Saved session must be a regular file with a single link: " + path_);
    }

    // Ownership passes from the handle to the descriptor, then to the stream.
    const int fd = _open_osfhandle((intptr_t)handle, _O_RDONLY | _O_BINARY | _O_NOINHERIT);
    if (fd < 0)
    {
      CloseHandle(handle);
      FAILURE(Runtime, "Cannot attach saved session handle: " + path_);
    }
    file_.reset(_fdopen(fd, "rb"));
    if (!file_)
    {
      _close(fd);
      FAILURE(Runtime, "Cannot read saved session: " + path_);
    }
  }

  FILE* get() const { return file_.get(); }
  const char* path() const { return path_.c_str(); }

  void consume()
  {
    HANDLE handle = (HANDLE)_get_osfhandle(_fileno(file_.get()));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info) || info.nNumberOfLinks != 1)
      FAILURE(Runtime, "Cannot verify saved session before deletion: " + path_);
    FILE_DISPOSITION_INFO disposition{ TRUE };
    if (!SetFileInformationByHandle(handle, FileDispositionInfo, &disposition, sizeof(disposition)))
    {
      const DWORD error = GetLastError();
      FAILURE(Runtime, "Cannot consume saved session " + path_ +
        " (Windows error " + std::to_string(error) + ")");
    }
    file_.reset();
  }

private:
  std::string path_;
  std::unique_ptr<FILE, int (*)(FILE*)> file_{nullptr, &fclose};
};
#endif

// The destination is replaced only after a complete, flushed and closed save.
class CSnapshotFile
{
public:
  static constexpr std::uint32_t state_magic = 0xa1fae540;

  static bool same_file(const std::string& a, const std::string& b) try
  {
    if (a.empty() || b.empty())
      return false;
    namespace fs = std::filesystem;
    if (fs::exists(a) && fs::exists(b))
      return fs::equivalent(a, b);
    const auto left = fs::weakly_canonical(fs::absolute(a));
    const auto right = fs::weakly_canonical(fs::absolute(b));
#if defined(_WIN32)
    return _wcsicmp(left.c_str(), right.c_str()) == 0;
#else
    return left == right;
#endif
  }
  catch (const std::filesystem::filesystem_error& error) {
    FAILURE(Configuration, std::string("Cannot compare image paths: ") + error.what());
  }

  explicit CSnapshotFile(const char* destination, bool replace = true)
    : destination_(destination), replace_(replace)
  {
    static std::atomic<unsigned long> sequence{0};
    for (unsigned attempt = 0; attempt < 100; ++attempt)
    {
#if defined(_WIN32)
      const auto process = _getpid();
#else
      const auto process = getpid();
#endif
      temporary_ = destination_ + ".tmp-" + std::to_string(process) + "-" +
        std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
#if defined(_WIN32)
      if (!replace_)
      {
        if (open_session()) return;
        continue;
      }
      int fd = _open(temporary_.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
        _S_IREAD | _S_IWRITE);
#else
      int fd = open(temporary_.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
#endif
      if (fd < 0)
      {
        if (errno == EEXIST) continue;
        FAILURE(Runtime, "Can't create temporary state file " + temporary_ + ": " + std::strerror(errno));
      }
#if defined(_WIN32)
      file_ = _fdopen(fd, "wb");
#else
      file_ = fdopen(fd, "wb");
#endif
      if (!file_)
      {
#if defined(_WIN32)
        _close(fd);
#else
        close(fd);
#endif
        std::remove(temporary_.c_str());
        FAILURE(Runtime, "Can't open temporary state stream");
      }
      return;
    }
    FAILURE(Runtime, "Can't allocate a unique temporary state file");
  }

  ~CSnapshotFile()
  {
    if (file_) fclose(file_);
#if defined(_WIN32)
    if (!replace_) return; // Windows owns the temporary session name.
#endif
    if (!temporary_.empty()) std::remove(temporary_.c_str());
  }
  CSnapshotFile(const CSnapshotFile&) = delete;
  CSnapshotFile& operator=(const CSnapshotFile&) = delete;
  FILE* get() const { return file_; }

  void finish()
  {
    if (!file_) return;
    if (ferror(file_) || fflush(file_) != 0)
      FAILURE(Runtime, "Unable to flush system state");
#if defined(_WIN32)
    if (_commit(_fileno(file_)) != 0)
#else
    if (fsync(fileno(file_)) != 0)
#endif
      FAILURE(Runtime, "Unable to persist system state");
#if defined(_WIN32)
    if (!replace_)
    {
      // Keep the file alive through fclose and the final suspend checks.
      HANDLE handle = (HANDLE)_get_osfhandle(_fileno(file_));
      HANDLE copy;
      if (!DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS))
        FAILURE(Runtime, "Unable to retain temporary saved session");
      session_.reset(copy);
    }
#endif
    FILE* closing = file_;
    file_ = nullptr;
    if (fclose(closing) != 0)
      FAILURE(Runtime, "Unable to finish writing system state");
  }

  void publish()
  {
    finish();
#if defined(_WIN32)
    if (!replace_)
    {
      // Publish without replacing a saved session, then drop the temporary link.
      if (!CreateHardLinkA(destination_.c_str(), temporary_.c_str(), nullptr))
      {
        const DWORD error = GetLastError();
        FAILURE(Runtime, "Unable to link saved session " + destination_ +
          " (Windows error " + std::to_string(error) + ")");
      }
      session_.reset();
      return;
    }
    if (!MoveFileExA(temporary_.c_str(), destination_.c_str(), MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING))
    {
      const DWORD error = GetLastError();
      FAILURE(Runtime, "Unable to publish state file " + destination_ +
        " (Windows error " + std::to_string(error) + ")");
    }
#else
    if (!replace_)
    {
      // Leave the temporary name for the destructor to remove.
      if (link(temporary_.c_str(), destination_.c_str()) != 0)
        FAILURE(Runtime, "Unable to publish state file " + destination_ + ": " + std::strerror(errno));
      return;
    }
    if (std::rename(temporary_.c_str(), destination_.c_str()) != 0)
      FAILURE_1(Runtime, "Unable to publish state file %s", destination_.c_str());
#endif
    temporary_.clear();
  }

private:
#if defined(_WIN32)
  // Force Stop bypasses destructors, so arm deletion before writing guest data.
  bool open_session()
  {
    HANDLE handle = CreateFileA(temporary_.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
      CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
      const DWORD error = GetLastError();
      if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) return false;
      FAILURE(Runtime, "Cannot create temporary saved session " + temporary_ +
        " (Windows error " + std::to_string(error) + ")");
    }

    const int fd = _open_osfhandle((intptr_t)handle, _O_WRONLY | _O_BINARY | _O_NOINHERIT);
    if (fd < 0)
    {
      CloseHandle(handle);
      FAILURE(Runtime, "Cannot attach temporary saved session handle");
    }
    file_ = _fdopen(fd, "wb");
    if (!file_)
    {
      _close(fd);
      FAILURE(Runtime, "Cannot open temporary saved session stream");
    }
    return true;
  }

  std::unique_ptr<void, decltype(&CloseHandle)> session_{nullptr, &CloseHandle};
#endif
  std::string destination_;
  bool replace_;
  std::string temporary_;
  FILE* file_ = nullptr;
};

// The media prefix and ordinary snapshot share one temporary file and one publish.
class CSuspendMedia
{
public:
  struct Drive
  {
    std::string image; // An empty name records an ejected drive.
    bool floppy;
    bool read_only;
  };

  const std::map<std::string, Drive>& drives() const { return drives_; }

  void add(const std::string& device, const std::string& image, bool floppy, bool read_only)
  {
    if (drives_.size() >= max_drives || device.empty() || device.size() > max_device ||
        image.size() > max_image || device.find('\0') != std::string::npos ||
        image.find('\0') != std::string::npos)
      FAILURE(Runtime, "Invalid suspend media entry");
    if (!drives_.emplace(device, Drive{image, floppy, read_only}).second)
      FAILURE(Runtime, "Duplicate suspend media device");
  }

  Drive take(const std::string& device)
  {
    auto entry = drives_.extract(device);
    if (entry.empty())
      FAILURE(Configuration, "No saved media for " + device);
    return std::move(entry.mapped());
  }

  void write(FILE* f) const
  {
    check_start(f);
    write_word(f, magic);
    write_word(f, version);
    write_word(f, static_cast<Word>(drives_.size()));
    for (const auto& [device, drive] : drives_)
    {
      write_word(f, (drive.floppy ? floppy_flag : 0) | (drive.read_only ? protected_flag : 0));
      write_string(f, device);
      write_string(f, drive.image);
    }
  }

  // Leave the stream at the normal snapshot header, including for older saves.
  static std::optional<CSuspendMedia> read(FILE* f)
  {
    check_start(f);
    const Word tag = read_word(f);
    if (tag == CSnapshotFile::state_magic)
    {
      if (fseek(f, 0, SEEK_SET))
        FAILURE(Runtime, "Cannot rewind snapshot");
      return std::nullopt;
    }
    if (tag != magic || read_word(f) != version)
      FAILURE(Runtime, "Unknown suspend media format");
    const Word count = read_word(f);
    if (count > max_drives)
      FAILURE(Runtime, "Too many suspend media devices");

    CSuspendMedia media;
    for (Word i = 0; i < count; ++i)
    {
      const Word flags = read_word(f);
      if (flags & ~(floppy_flag | protected_flag))
        FAILURE(Runtime, "Invalid suspend media flags");
      const auto device = read_string(f, max_device);
      const auto image = read_string(f, max_image);
      media.add(device, image, (flags & floppy_flag) != 0, (flags & protected_flag) != 0);
    }

    fpos_t body;
    if (fgetpos(f, &body) || read_word(f) != CSnapshotFile::state_magic || fsetpos(f, &body))
      FAILURE(Runtime, "Missing snapshot after suspend media");
    return media;
  }

private:
  using Word = std::uint32_t;
  static constexpr Word magic = 0x4d534540, version = 1;
  static constexpr Word floppy_flag = 1, protected_flag = 2;
  static constexpr Word max_drives = 32, max_device = 4096, max_image = 32768;
  std::map<std::string, Drive> drives_;

  static void check_start(FILE* f)
  {
    if (!f || ftell(f) != 0)
      FAILURE(Runtime, "Suspend media must precede the snapshot");
  }

  static void write_word(FILE* f, Word value)
  {
    if (fwrite(&value, sizeof(value), 1, f) != 1)
      FAILURE(Runtime, "Cannot write suspend media");
  }

  static Word read_word(FILE* f)
  {
    Word value;
    if (fread(&value, sizeof(value), 1, f) != 1)
      FAILURE(Runtime, "Incomplete suspend media");
    return value;
  }

  static void write_string(FILE* f, const std::string& value)
  {
    write_word(f, static_cast<Word>(value.size()));
    if (fwrite(value.data(), 1, value.size(), f) != value.size())
      FAILURE(Runtime, "Cannot write suspend media path");
  }

  static std::string read_string(FILE* f, Word limit)
  {
    const Word length = read_word(f);
    if (length > limit)
      FAILURE(Runtime, "Suspend media path too long");
    std::string value(length, '\0');
    if (fread(value.data(), 1, length, f) != length)
      FAILURE(Runtime, "Incomplete suspend media path");
    return value;
  }
};

#endif
