/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2026 by gdwnldsKSC
 * Copyright (C) 2026 by GenSayer
 *
 * WWW    : https://github.com/ES40-Emu/es40
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * Although this is not required, the author would appreciate being notified of,
 * and receiving any modifications you may make to the source code that might serve
 * the general public.
 *
 */

/**
 * \file
 * Contains definitions to use a file as a disk image.
 *
 * $Id$
 *
 * X-1.8        Added BIN/CUE support via private extension methods.
 *              No changes to public interface or existing behaviour.
 *
 * X-1.7        Camiel Vanderhoeven                             09-JAN-2008
 *      Save disk state to state file.
 *
 * X-1.6        Camiel Vanderhoeven                             06-JAN-2008
 *      Support changing the block size (required for SCSI, ATAPI).
 *
 * X-1.5        Camiel Vanderhoeven                             04-JAN-2008
 *      64-bit file I/O.
 *
 * X-1.4        Camiel Vanderhoeven                             02-JAN-2008
 *      Comments.
 *
 * X-1.3        Camiel Vanderhoeven                             28-DEC-2007
 *      Keep the compiler happy.
 *
 * X-1.2        Camiel Vanderhoeven                             20-DEC-2007
 *      Close files and free memory when the emulator shuts down.
 *
 * X-1.1        Camiel Vanderhoeven                             12-DEC-2007
 *      Initial version in CVS.
 **/

#if !defined(__DISKFILE_H__)
#define __DISKFILE_H__

#include "Disk.h"
#include "DiskFileBinCue.h"
#include <atomic>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

enum class EDiskFileMediaAction
{
  ChangeImage,
  CreateBlankFloppy,
  Eject,
  SetReadOnly
};

using DiskFileMediaCompletion = std::shared_ptr<std::promise<bool>>;

struct SDiskFileMediaAction
{
  EDiskFileMediaAction type;
  std::string path;
  size_t image_size;
  bool read_only;
  bool force_locked;
  DiskFileMediaCompletion completion = {};
};

/**
 * Thread-safe mailbox shared with the UI.
 */
class CDiskFileMediaMailbox
{
  friend class CDiskFile;
public:
  CDiskFileMediaMailbox(const std::string& name, const std::string& label,
                        bool floppy, bool initial_read_only);

  bool request_image_change(const char* path,
                            bool force_locked = false,
                            const DiskFileMediaCompletion& completion = {}) noexcept;
  bool request_blank_floppy(const char* path, size_t image_size) noexcept;
  bool request_eject(bool force_locked = false,
                     const DiskFileMediaCompletion& completion = {}) noexcept;
  bool request_read_only_toggle() noexcept;
  bool take_pending_actions(std::deque<SDiskFileMediaAction>& actions) noexcept;
  bool has_pending_actions() const noexcept
  {
    return actions_pending.load(std::memory_order_acquire);
  }
  void deactivate() noexcept;
  void reconcile_read_only(bool actual_value) noexcept;
  void update_mounted_image(const std::string& path) noexcept;

  const std::string& name() const { return device_name; }
  const std::string& label() const { return device_label; }
  std::string mounted_image_path() const;
  std::string mounted_image_name() const;
  bool is_floppy() const { return floppy_device; }
  bool displayed_read_only() const
  {
    return read_only.load(std::memory_order_acquire);
  }
  bool media_locked() const
  {
    return guest_locked.load(std::memory_order_acquire);
  }
  void update_media_lock(bool locked) noexcept
  {
    guest_locked.store(locked, std::memory_order_release);
  }

private:
  std::string device_name;
  std::string device_label;
  bool floppy_device;
  std::atomic<bool> read_only;
  std::atomic<bool> guest_locked;
  bool active;
  std::atomic<bool> actions_pending;
  mutable std::mutex mutex;
  std::string mounted_image;
  std::deque<SDiskFileMediaAction> pending_actions;
};

// Thread-safe snapshot; shared mailboxes remain safe after their drives close.
std::vector<std::shared_ptr<CDiskFileMediaMailbox> > disk_file_removable_media();
std::string disk_file_media_path(const std::string& path);

/**
 * \brief Emulated disk that uses an image file.
 *
 * Supports raw/ISO images, fixed QCOW2 disks, and BIN/CUE images.
 * CUE files always select BIN/CUE. Other recognized extensions select the
 * reader unless explicit auto enables header detection. Otherwise format
 * selects the reader for an unknown extension. Unrecognized image content
 * falls back to raw. CUE parse failures retain the raw fallback on initial
 * loading; a failed media change keeps the mounted image.
 **/
class CDiskFile : public CDisk
{
public:
  CDiskFile(CConfigurator* cfg, CSystem* sys, CDiskController* c,
            int idebus, int idedev, class CSuspendMedia* media = nullptr);
  virtual         ~CDiskFile(void);
  virtual int     RestoreState(FILE* f) override;

  virtual bool    seek_byte(off_t_large byte);
  virtual size_t  read_bytes(void* dest, size_t bytes);
  virtual size_t  write_bytes(void* src, size_t bytes);
  virtual void    flush();
  virtual void    prepare_snapshot() override;
  virtual void    flush_storage() override { prepare_snapshot(); }
  virtual std::string snapshot_identity() const override;
  void            capture_suspend_media(CSuspendMedia& media);
  void            prepare_suspend_media() override;
  void            resume_media_requests() override;
  virtual bool    eject_media() override;

  bool            reload_file(const char* filename);
  bool            change_media(const char* filename);
  bool            set_read_only(bool read_only);
  virtual void    check_state() override;
  virtual void    scsi_select_me(int bus) override;
  virtual void    service_pending_media_actions() override;
  virtual bool    has_pending_media_actions() const noexcept override
  {
    return media_mailbox && media_mailbox->has_pending_actions();
  }
  FILE*           get_handle() { return handle; }

  // ---------------------------------------------------------------
  // BIN/CUE query interface (safe to call even for ISO images;
  // returns sane defaults when bin/cue is not active).
  // ---------------------------------------------------------------
  bool            is_bincue_image()  const { return is_bincue; }
  int             get_track_count()  const { return track_count; }

  /**
   * \brief Return a pointer to track \a idx, or nullptr if out of range.
   *
   * Valid indices are 0 .. get_track_count()-1.
   * Returns nullptr when bin/cue is not active.
   **/
  const CueTrack* get_track(int idx) const
  {
    if (!is_bincue || !tracks || idx < 0 || idx >= track_count)
      return nullptr;
    return &tracks[idx];
  }

  /**
   * \brief Return the track that contains \a lba, or nullptr.
   **/
  const CueTrack* get_track_for_lba(long lba) const;

protected:
  FILE*       handle   = nullptr;
  std::string filename;

private:
  virtual void    media_lock_changed(bool locked) override;

  struct Qcow2State
  {
    u64 virtual_size = 0;
    u64 cluster_size = 0;
    u64 l1_offset = 0;
    u64 refcount_table_offset = 0;
    u64 incompatible = 0;
    u32 version = 0;
    u32 refcount_table_clusters = 0;
    std::vector<u64> l1;
    std::vector<u64> refcount_table;
    std::unique_ptr<FILE, int (*)(FILE*)> backing{nullptr, &fclose};
    std::unique_ptr<Qcow2State> backing_qcow2;
    std::string backing_filename;
    std::string backing_identity;
    u64 backing_size = 0;
    bool backing_is_qcow2 = false;
    bool failed = false;
  };
  std::unique_ptr<Qcow2State> qcow2;
  bool            floppy_device = false;
  std::shared_ptr<CDiskFileMediaMailbox> media_mailbox;
  std::recursive_mutex media_action_mutex;
  std::string mounted_media;

  // ------------------------------------------------------------------
  // BIN/CUE internal state
  // All members are initialised in the constructor and reset by
  // reset_bincue_state().  Nothing here is touched by the ISO/raw path.
  // ------------------------------------------------------------------
  bool            is_bincue;          ///< True while a .cue is loaded
  CueTrack*       tracks;             ///< Heap-allocated track array
  int             track_count;        ///< Elements in tracks[]
  long            current_lba;        ///< Logical LBA of current position
  off_t_large     logical_byte_pos;   ///< Logical byte position (LBA * 2048)

  // Internal helpers ------------------------------------------------
  bool            load_file_transactional(const char* filename,
                                           bool allow_autocreate,
                                           bool allow_cue_fallback);
  bool            create_blank_floppy(const char* filename,
                                      size_t image_size);
  void            reset_bincue_state();
  bool            try_parse_cue(const char* cue_path);
  bool            open_bin_files();
  void            close_bin_handles();
  bool            flush_before_media_change();
  FILE*           open_raw_writer(const char* path, const char* mode = "rb+") const;
  FILE*           open_image(const char* path, const char* mode) const;
  bool            close_image(FILE*& image, const char* path) const noexcept;

  // I/O at physical file offsets; callers maintain the logical disk position.
  size_t          read_file(FILE* image, u64 offset, void* data,
                            size_t count, bool exact = true);
  void            write_file(FILE* image, u64 offset, const void* data,
                             size_t count);
  void            sync_image();
  std::string     file_identity(FILE* image) const;
  std::string     removable_identity() const;
  void            check_restart_image(const char* expected, const char* base);

  // QCOW2 metadata and cluster translation; the file remains owned here.
  bool            qcow2_probe(FILE* image);
  void            qcow2_create(u64 size, const char* backing_file,
                               const char* backing_format = "raw");
  void            qcow2_open(const char* image_path,
                             const char* expected_backing_format = nullptr);
  void            qcow2_open(FILE* image, const char* image_path,
                             Qcow2State* info, bool readonly,
                             std::vector<std::string> ancestors = {});
  static bool     qcow2_same_backing(const Qcow2State* left,
                                     const Qcow2State* right);
  FILE*           qcow2_open_backing(const char* image_path,
                                     std::string& backing_filename);
  void            qcow2_read(FILE* image, Qcow2State* info,
                             u64 offset, void* data, size_t count);
  void            qcow2_write(u64 offset, const void* data, size_t count);
  void            qcow2_parse_header(FILE* image, Qcow2State* info,
                                     u64 physical_size, bool readonly);
  void            qcow2_check_metadata(FILE* image, Qcow2State* info,
                                       u64 physical_size);
  u64             qcow2_read_l2_entry(FILE* image, Qcow2State* info,
                                      u64 index, u64* table = nullptr);
  void            qcow2_set_dirty(bool dirty);
  u64             qcow2_allocate_cluster(const u8* contents);

  CueTrackMode    parse_mode_string(const char* mode_str,
                                    int& sector_size,
                                    int& data_offset,
                                    int& data_size);

  bool            lba_to_file_position(long lba,
                                       int& track_idx,
                                       off_t_large& file_offset) const;

                                       // MSF <-> LBA helpers (static: no instance state required)
                                       static long     msf_to_lba(int m, int s, int f);
                                       static void     lba_to_msf(long lba, int& m, int& s, int& f);
                                       static char     path_separator();
};

#endif // !defined(__DISKFILE_H__)
