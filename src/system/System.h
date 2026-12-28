/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2025-2026 by gdwnldsKSC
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
  * Contains the definitions for the emulated Typhoon Chipset devices.
  *
  * $Id$
  *
  * X-1.34       Camiel Vanderhoeven                             26-MAR-2008
  *      Fix compiler warnings.
  *
  * X-1.33       Camiel Vanderhoeven                             14-MAR-2008
  *      Formatting.
  *
  * X-1.32       Camiel Vanderhoeven                             14-MAR-2008
  *   1. More meaningful exceptions replace throwing (int) 1.
  *   2. U64 macro replaces X64 macro.
  *
  * X-1.31       Camiel Vanderhoeven                             13-MAR-2008
  *      Create init(), start_threads() and stop_threads() functions.
  *
  * X-1.30       Camiel Vanderhoeven                             11-MAR-2008
  *      Named, debuggable mutexes.
  *
  * X-1.29       Camiel Vanderhoeven                             05-MAR-2008
  *      Multi-threading version.
  *
  * X-1.28       Camiel Vanderhoeven                             04-MAR-2008
  *      Support some basic MP features. (CPUID read from C-Chip MISC
  *      register, inter-processor interrupts)
  *
  * X-1.27       Camiel Vanderhoeven                             26-FEB-2008
  *      Added CF8/CFC method for getting at PCI config space.
  *
  * X-1.26       Camiel Vanderhoeven                             08-FEB-2008
  *      Show originating device name on memory errors.
  *
  * X-1.25       Camiel Vanderhoeven                             04-FEB-2008
  *      Corrected a typo in the definition of PTE_SHIFT (2 should be 12)
  *      that caused an OpenVMS procgone bugcheck.
  *
  * X-1.24       Camiel Vanderhoeven                             01-FEB-2008
  *      Avoid unnecessary shift-operations to calculate constant values.
  *
  * X-1.23       Camiel Vanderhoeven                             08-JAN-2008
  *      Layout of comments.
  *
  * X-1.22       Camiel Vanderhoeven                             08-JAN-2008
  *      Split out chipset registers.
  *
  * X-1.21       Camiel Vanderhoeven                             07-JAN-2008
  *      DMA scatter/gather access. Split out some things.
  *
  * X-1.20       Camiel Vanderhoeven                             02-JAN-2008
  *      Comments.
  *
  * X-1.19       Camiel Vanderhoeven                             10-DEC-2007
  *      Added get_cpu
  *
  * X-1.18       Camiel Vanderhoeven                             10-DEC-2007
  *      Use configurator.
  *
  * X-1.17       Camiel Vanderhoeven                             2-DEC-2007
  *      Added support for code profiling, and for direct operations on the
  *      Tsunami/Typhoon's interrupt registers.
  *
  * X-1.16       Brian Wheeler                                   1-DEC-2007
  *      Added panic.
  *
  * X-1.15       Camiel Vanderhoeven                             16-NOV-2007
  *      Replaced PCI_ReadMem and PCI_WriteMem with PCI_Phys.
  *
  * X-1.14       Camiel Vanderhoeven                             18-APR-2007
  *      Faster lockstep mechanism (send info 50 cpu cycles at a time)
  *
  * X-1.13       Camiel Vanderhoeven                             11-APR-2007
  *      Moved all data that should be saved to a state file to a structure
  *      "state".
  *
  * X-1.12       Camiel Vanderhoeven                             10-APR-2007
  *      Replaced LoadROM(...) and SelectROM() calls with a single LoadROM()
  *      call. (See System.cpp, X-1.23).
  *
  * X-1.11       Camiel Vanderhoeven                             10-APR-2007
  *      Removed obsolete ROM-handling code.
  *
  * X-1.10       Camiel Vanderhoeven                             30-MAR-2007
  *      Added old changelog comments.
  *
  * X-1.9        Camiel Vanderhoeven                             1-MAR-2007
  *      Removes $-sign from variable names. The Sun C-compiler can't handle
  *      these.
  *
  * X-1.8        Camiel Vanderhoeven                             18-FEB-2007
  *      Added iSSCycles variable to handle cycle-counting/slow-clocking in
  *      single-step mode.
  *
  * X-1.7        Camiel Vanderhoeven                             16-FEB-2007
  *   a) Replaced DoClock with run and single_step.
  *   b) Added support for slow-clocked devices.
  *
  * X-1.6        Camiel Vanderhoeven                             12-FEB-2007
  *      Added comments.
  *
  * X-1.5        Brian Wheeler                                   7-FEB-2007
  *      CSystem constructor takes filename of configuration file as an
  *      argument.
  *
  * X-1.4        Camiel Vanderhoeven                             7-FEB-2007
  *      Added trace (pointer to CTraceEngine)
  *
  * X-1.3        Brian Wheeler                                   3-FEB-2007
  *      Formatting.
  *
  * X-1.2        Brian Wheeler                                   3-FEB-2007
  *      Add support for configuration file.
  *
  * X-1.1        Camiel Vanderhoeven                             19-JAN-2007
  *      Initial version in CVS.
  *
  * \author Camiel Vanderhoeven
  **/
#include "emu/SystemComponent.h"
#include "CPU/TraceEngine.h"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#if !defined(INCLUDED_SYSTEM_H)
#define INCLUDED_SYSTEM_H

class CDisplayOutput;
class CISABus;
class TurboChannel;
class QmpInput;
class CResumeFile;
class CSuspendMedia;
class KeyboardInput;
class MouseInput;
class QueuedInput;
class vga_device;

#if defined(PROFILE)
#define PROFILE_FROM      U64(0x8000)
#define PROFILE_TO        U64(0x1a81c0)
#define PROFILE_AFTER     U64(0x200000)
#define PROFILE_BUCKSIZE  16
#define PROFILE_LENGTH    (PROFILE_TO - PROFILE_FROM)
#define PROFILE_INSTS     (PROFILE_LENGTH / 4)
#define PROFILE_BUCKETS   (PROFILE_INSTS / PROFILE_BUCKSIZE)
#define PROFILE_YN(a) \
    ((a >= PROFILE_FROM) && (a < PROFILE_TO) && profile_started)
#define PROFILE_BUCKET(a) \
  profile_buckets[(a - PROFILE_FROM) / 4 / PROFILE_BUCKSIZE]
#define PROFILE_DO(a)                    \
  if((a & (~U64(0x3))) >= PROFILE_AFTER) \
    profile_started = true;              \
  if(PROFILE_YN(a))                      \
  {                                      \
    PROFILE_BUCKET(a)++;                 \
    profiled_insts++;                    \
  }

extern u64    profile_buckets[PROFILE_BUCKETS];
extern u64    profiled_insts;
extern bool   profile_started;
#endif
#if defined(LS_MASTER) || defined(LS_SLAVE)
extern char* dbg_strptr;
#endif

/// Structure used for mapping memory ranges to devices.
struct SMemoryUser
{
  CSystemComponent* component;  /**< Device that occupies this range. */
  int                 index;      /**< Index within the device. Used by devices that occupy more than one range. */
  u64                 base;       /**< Address of first byte. */
  u64                 length;     /**< Number of bytes in range. */
  // Geometry only: another range's span intersects this one. Recomputed on
  // every registration or remap; eligibility is always queried live.
  bool                may_overlap = true;
};

/// Structure used for configuration values.
struct SConfig
{
  char* key;    /**< Name of the value. */
  char* value;  /**< Value of the value. */
};

/// RAM, mapped devices and lifecycle shared by the emulated systems.
class CSystem
{
public:
  void          DumpMemory(unsigned int filenum);
  char* PtrToMem(u64 address);
  unsigned int  get_memory_bits() const;
  char* ram_data() const noexcept { return static_cast<char*>(memory); }
  virtual u64 ram_offset(u64 address) const noexcept { return address; }
  // Only offsets into shared DRAM may be retained in the CPU's fast paths.
  struct RamMapping {
    u64 offset;
    char* local = nullptr;
  };
  enum class RamAccess { Read, Write, Probe };
  virtual RamMapping map_ram(u64 address, const CSystemComponent*, RamAccess) {
    return {ram_offset(address)};
  }
  virtual bool bypasses_cpu_cache(u64) const noexcept { return false; }
  virtual u64 linear_ram_size() const noexcept { return U64(1) << iNumMemoryBits; }
  virtual u64 direct_ram_size() const noexcept { return linear_ram_size(); }
  virtual u64 default_cpu_hz() const noexcept { return 500000000; }
  enum class Ev4SromFormat { Invalid, LsbFirstStream, MsbFirstDump, ParallelPromD0 };
  virtual Ev4SromFormat ev4_srom_format(u64 bytes, size_t stream_bytes) const noexcept {
    return bytes == stream_bytes ? Ev4SromFormat::LsbFirstStream : Ev4SromFormat::Invalid;
  }
  virtual void observe_srom_tx(bool) {}
  bool          RestoreState(const char* fn);
#if defined(_WIN32) && !defined(IDB)
  void          RestoreOnce(std::unique_ptr<CResumeFile> file);
#endif
  void          SaveState(const char* fn, bool suspend = false);
  void          flush_storage();
  virtual bool  has_interval_timer() const noexcept { return false; }
  virtual u64   interval_timer_period_ns() { return 0; }
  virtual void  interval_timer_tick() {}
  virtual u32   get_tick_seq() { return 0; }
  // A board can service a device deadline here and shorten the next CPU dispatch.
  virtual int   service_device_deadlines(std::chrono::steady_clock::time_point, int budget) { return budget; }
  virtual int   LoadROM() { return 0; }
  void          PrepareX86OptionROMMemory();
  u64           ReadMem(u64 address, int dsize, CSystemComponent* source);
  void          WriteMem(u64 address, int dsize, u64 data,
    CSystemComponent* source);
  // Take before device-private locks when it can perform DMA or mapped I/O. 
  // Recursive for nested device dispatch; never hold across thread waits/joins. 
  // Host callbacks already holding a host lock must not wait here.
  std::recursive_mutex& get_device_bus_mutex() const { return device_bus_mutex; }
  // One lazy time sample per mapped transaction or lifecycle operation.
  // Host bookkeeping only; nested accesses restore their caller's sample.
  std::chrono::steady_clock::time_point device_access_time() const;
  void          Run();
  int           SingleStep();

  enum class RunState { Prelaunch, Running, Paused };
  RunState get_run_state() const noexcept { return m_run_state.load(std::memory_order_acquire); }
#if defined(IDB)
  void          SetDebugRunning(bool running) noexcept;
#endif

  void          init();
  void          start_threads(bool cpus_only = false);
  bool          stop_threads(bool suspend = false);

  // True while we are performing an in-process reset (stop/reset/start).
  // Devices (S3/SDL) use this to PAUSE instead of destroying the window.
  void          SetResetInProgress(bool v) { m_reset_in_progress.store(v, std::memory_order_release); }
  bool          IsResetInProgress() const { return m_reset_in_progress.load(std::memory_order_acquire); }

  int           RegisterMemory(CSystemComponent* component, int index,
    u64 base, u64 length);
  int           RegisterComponent(CSystemComponent* component);
  void          UnregisterComponent(CSystemComponent* component);
  static constexpr int kMaxCPUs = 6;
  int cpu_slots() const noexcept;
  virtual bool cpu_starts_at_reset(int cpu) const noexcept { return cpu == 0; }
  int           RegisterCPU(class CAlphaCPU* cpu);
  void          register_isa_bus(unsigned bus, CISABus& owner);
  void          register_turbochannel(TurboChannel& bus);
  virtual void  attach_board_devices(CConfigurator* cfg) = 0;
  CISABus*      isa_bus(unsigned bus) const;
  TurboChannel* turbochannel() const { return tc_bus; }
  // Fixed-address decode ranges are placed by the board, on whichever I/O bus it has.
  virtual void  register_legacy_io(CSystemComponent& device, int index, int bus, u32 port, u32 length, int max_dsize);
  virtual void  register_legacy_mem(CSystemComponent& device, int index, int bus, u32 address, u32 length);
  // A zero length disables the programmable ISA memory window.
  virtual void  set_isa_memory_window(CSystemComponent& device, int index, int bus, u32 address, u32 length, int max_dsize);

  bool has_vga_device(const vga_device* exclude = nullptr) const noexcept;
  bool graphics_multihead_enabled() const noexcept { return graphics_multihead; }
  // Unambiguous fallback for missing firmware metadata; null for zero/many.
  const vga_device* get_sole_vga_device() const noexcept;

  struct SDisplayOutput
  {
    const CSystemComponent* component;
    const CDisplayOutput* output;
  };
  // Query completed devices for outputs
  std::vector<SDisplayOutput> get_display_outputs() const;

  virtual void  ResetMem(unsigned int membits);

  CAlphaCPU* get_cpu(int cpunum) const { return acCPUs[cpunum]; };
  int           get_cpu_num() const { return iNumCPUs; };

  // We determine the PALcode (native or optimized C++ replacements) during config ingestion
  // if any CPU has nohle = true set. If any single CPU has it set, we apply to all
  void          request_native_pal(const char* why)
  {
    if (!bNativePal)
      printf("%%SYS-I-NATIVEPAL: %s: running native PALcode on all CPUs, vmspal replacement routines disabled.\n", why);
    bNativePal = true;
  };
  bool          native_pal_requested() { return bNativePal; };

  virtual       ~CSystem();
  virtual KeyboardInput* keyboard_input();
  virtual MouseInput* mouse_input();
  virtual QueuedInput* queued_input();
  bool observe_network_activity(std::atomic<bool>& flag) noexcept;
  unsigned int  iNumMemoryBits;

  void          panic(char* message, int flags);

#define PANIC_NOSHUTDOWN  0
#define PANIC_SHUTDOWN    1
#define PANIC_ASKSHUTDOWN 2
#define PANIC_LISTING     4
  // Shared by JIT stores and LL/SC. 64-byte spacing avoids false sharing on
  // 64-byte host cache lines. JIT code keeps these addresses until destruction.
  struct alignas(64) LLBucket {
    std::atomic<u64> sequence;
    std::atomic<u8> lock;
  };
  static_assert(std::is_standard_layout<LLBucket>::value, "JIT LL bucket layout");
  static_assert(sizeof(LLBucket) == 64, "JIT LL bucket stride");
  static_assert(offsetof(LLBucket, sequence) == 0, "JIT LL sequence offset");
  static_assert(offsetof(LLBucket, lock) == 8, "JIT LL lock offset");
  static const u32 kLLBuckets = 65536;   // 64B-line hash; power of two
  static_assert(kLLBuckets == 65536, "JIT LL bucket hash mask");
  LLBucket*     ll_buckets() { return m_ll_buckets; }
  static_assert(sizeof(std::atomic<u8>) == 1, "JIT LL watch byte layout");
  std::atomic<u8>* ll_watch_data() { return m_ll_watch.get(); }
  bool ll_page_watched(u64 phys) const {
    return m_ll_watch_pages[(size_t)(phys >> 13)].load(std::memory_order_acquire) != 0;
  }

  // First LDx_L on a line waits for these scopes before enabling its watch.
  // Native stores that skip the bucket lock must run inside a scope.
  class JitExecutionGuard {
  public:
    JitExecutionGuard(CSystem* system, int cpuid);
    ~JitExecutionGuard();
    JitExecutionGuard(const JitExecutionGuard&) = delete;
    JitExecutionGuard& operator=(const JitExecutionGuard&) = delete;
  private:
    CSystem* system;
    int cpuid;
  };

  // A host wait inside that scope (idle nap) stores nothing, so a first LDx_L
  // watch need not wait for it. Leaving re-enters through the freeze check.
  class JitExecutionPause {
  public:
    JitExecutionPause(CSystem* system, int cpuid);
    ~JitExecutionPause();
    JitExecutionPause(const JitExecutionPause&) = delete;
    JitExecutionPause& operator=(const JitExecutionPause&) = delete;
  private:
    CSystem* system;
    int cpuid;
  };

  // LDx_L and STx_C accept naturally aligned 32- or 64-bit accesses.
  virtual u64   cpu_read_locked(int cpuid, u64 phys, int size_bits,
                                CSystemComponent* source);   // LDx_L: read and reserve atomically
  void          cpu_write_ram(u64 phys, int size_bits, u64 value); // CPU store + reservation invalidation
  virtual u64   cpu_stx_c(int cpuid, u64 phys, int size_bits, u64 value,
                          CSystemComponent* source);          // STx_C: 1 = success
  virtual void  cpu_clear_lock(int cpuid);                     // exception/interrupt: drop the lock

  // Detected-idle naps on SMP guests. A CPU arms the physical 64-byte lines
  // its idle loop reads; a store to one changes that line's LL bucket
  // sequence. Other CPUs compare sequences at each JIT chain boundary and wake
  // the napper, so a dispatch by plain store (Tru64 thread_setrun) is seen
  // without an IPI. Bucket aliases only cause early wakes.
  static const int kIdleWatchLines = 16;
  bool          idle_watch_arm(int cpuid, const u64* lines, int n);   // false: nothing armed
  void          idle_watch_disarm(int cpuid);
  bool          idle_watch_fired(int cpuid) const;  // a watched line was stored since arming
  void          idle_watch_poll(int cpuid) {        // wake other CPUs whose lines were stored
    if (m_idle_watchers.load(std::memory_order_acquire) & ~(1u << cpuid))
      idle_watch_wake(cpuid);
  }
  void          RequestSystemReset();
  bool          IsSystemResetRequested() const;
  bool          ProcessPendingReset();   // Returns true if a reset was performed.
#if !defined(IDB)
  bool          RequestSuspend(const char* configuration);
#endif
  void          RequestShutdown() noexcept;
  bool          IsShutdownRequested() const noexcept;

private:
  const u64 physical_address_mask;
  struct SDeviceAccessScope
  {
    explicit SDeviceAccessScope(const CSystem* system);
    ~SDeviceAccessScope();
    SDeviceAccessScope(const SDeviceAccessScope&) = delete;
    SDeviceAccessScope& operator=(const SDeviceAccessScope&) = delete;
    const CSystem* system;
    SDeviceAccessScope* previous;
    std::chrono::steady_clock::time_point sample{};
    bool sampled = false;
  };
  static thread_local SDeviceAccessScope* active_device_access;

protected:
  CSystem(CConfigurator* cfg, u64 address_mask, unsigned memory_bits);
  CConfigurator* config() const { return myCfg; }
  void destroy_components();
  void ram_mapping_changed();
  const std::vector<CSystemComponent*>& components() const { return acComponents; }

  // Recipients and coordinates captured before handlers; nested accesses may
  // remap registry entries without changing the outer transaction.
  struct SDecodeClaims
  {
    static constexpr int kMax = 16;
    int count = 0;
    SMemoryUser range[kMax];
    bool subtractive = false;
    void write(u64 address, int dsize, u64 data) const;
  };
  virtual void bind_board_devices() {}
  virtual void run_board_cpu() {}
  virtual bool supports_snapshots() const noexcept { return true; }
  void CheckForShutdown() const;
  virtual void select_bus_master(CSystemComponent*) {}
  virtual void flush_boot_rom() {}
  virtual void reset_chipset() {}
  virtual void release_halt() {}
  virtual void finish_board_restore() {}
  virtual bool lock_addresses_match(int cpuid, u64 locked, u64 address) const;
  bool cpu_lock_state(int cpuid, u64& address) const
  {
    const auto& reservation = m_ll_reservations[cpuid];
    address = reservation.address;
    const auto& bucket = m_ll_buckets[(address >> 6) & (kLLBuckets - 1)];
    return reservation.valid && reservation.sequence == bucket.sequence.load(std::memory_order_relaxed);
  }
  virtual void pio_write(u64 address, int dsize, u64 data, CSystemComponent* source);
  virtual bool allows_shared_access(u64 address, int dsize) const { return false; }
  virtual u64 read_unmapped(u64 address, int dsize, CSystemComponent* source);
  virtual void write_unmapped(u64 address, int dsize, u64 data, CSystemComponent* source) {}
  virtual void dispatch_mapped_write(u64 address, int dsize, u64 data, const SDecodeClaims& claims);

private:
  bool restore_state(FILE* f, const char* fn, bool strict);
  CSuspendMedia CaptureSuspendMedia();
  bool validate_snapshot(FILE* f, const char* fn, u64 memory_size) const;
  void recompute_range_overlaps();
  void collect_decode_claims(u64 address, int dsize, bool write,
    SDecodeClaims& claims, const CSystemComponent* source) const;
  void prepare_shared_access(u64 address, int dsize, bool write,
    const SDecodeClaims& claims, const CSystemComponent* source);
  u64 resolve_shared_read(u64 address, int dsize, const SDecodeClaims& claims,
    const CSystemComponent* source);
  [[noreturn]] void report_decode_overlap(u64 address, int dsize, bool write,
    const SDecodeClaims& claims, const CSystemComponent* source,
    const char* reason, const std::string& detail = std::string()) const;
  std::string describe_claimant(const SMemoryUser& range, u64 address) const;
  void log_shared_event(const std::string& key, const std::string& line);
  void note_pio_access(u64 address, int dsize, bool write, u64 data, int claims);
  void          CheckSuspend() const;
#if !defined(IDB)
  bool          ProcessPendingSuspend();
  std::mutex    m_suspend_mutex;
  std::string   m_suspend_file;
#endif
  void          reset_system_state();
  void          UpdateX86BIOSClock();
  std::atomic<bool> m_reset_requested{ false };
  // Host control request, deliberately outside serialized guest state.
  std::atomic<bool> m_shutdown_requested{ false };
  std::atomic<bool> m_reset_in_progress{ false };
  std::atomic<bool> m_x86_bios_clock_active{ false };
  u32           m_x86_bios_clock_initial_ticks{ 0 };
  u64           m_x86_bios_clock_elapsed_ticks{ 0 };
  std::chrono::steady_clock::time_point m_x86_bios_clock_epoch;
  // Mapped devices share PIO dispatch above main memory, followed by chipset decode (under device_bus_mutex).
  u64           pio_read(u64 address, int dsize, CSystemComponent* source);
  int           iNumCPUs;
  bool          bNativePal = false;
  // Only the owning CPU accesses its reservation while CPUs are running.
  struct alignas(64) LLReservation {
    u64 address = 0;
    u64 value = 0;
    u64 sequence = 0;
    bool valid = false;
  };
  static_assert(sizeof(LLReservation) == 64, "per-CPU LL reservation stride");
  LLReservation m_ll_reservations[kMaxCPUs];
  void clear_ll_reservations(); // CPUs must be stopped

  // RAM stores and LL/SC share the same 64-byte-line buckets. A generation
  // change invalidates a reservation even when the stored value is unchanged.
  LLBucket         m_ll_buckets[kLLBuckets];
  // One watch byte per physical 64-byte line keeps hash aliases unmarked.
  // Bits stay set and the map address stays fixed until RAM is reallocated.
  std::unique_ptr<std::atomic<u8>[]> m_ll_watch;
  std::unique_ptr<std::atomic<u8>[]> m_ll_watch_pages; // watched pages for write-DPC tags
  struct alignas(64) LLJitCpu {
    std::atomic<bool> active{false};
    unsigned depth = 0; // CPU thread only; counts nested execution scopes
  };
  LLJitCpu m_ll_jit_cpu[kMaxCPUs];
  std::atomic<bool> m_ll_jit_freeze{false};
  std::mutex m_ll_watch_setup;
  // Written by the owning CPU while its m_idle_watchers bit is clear. A reader
  // racing a re-arm sees mixed entries, which can only cause an early wake.
  struct alignas(64) IdleWatch {
    std::atomic<int> n{0};
    std::atomic<u32> bucket[kIdleWatchLines];
    std::atomic<u64> sequence[kIdleWatchLines];
  };
  IdleWatch m_idle_watch[kMaxCPUs];
  std::atomic<u32> m_idle_watchers{0};   // bit per CPU with an armed watch
  void idle_watch_wake(int cpuid);
  void allocate_ll_watch(); // called only when the RAM allocation changes
  void enter_ll_jit(int cpuid) noexcept;
  void watch_ll_line(int cpuid, u64 phys);
  void cpu_lock(int cpuid, u64 address, u64 value); // caller holds the RAM bucket
  bool cpu_take_lock(int cpuid, u64 address, u64* expected, bool* same_address);
  void cpu_lock_bucket(u32 bucket);

  // At most two buckets for a scalar access. Acquire in bucket order, including
  // at the hash wrap, and never call translation or device code while held.
  class CLLRAMGuard {
  public:
    CLLRAMGuard(CSystem* system, u64 phys); // aligned LDx_L/STx_C
    CLLRAMGuard(CSystem* system, u64 phys, int size_bits);
    ~CLLRAMGuard();
    CLLRAMGuard(const CLLRAMGuard&) = delete;
    CLLRAMGuard& operator=(const CLLRAMGuard&) = delete;
    void invalidate();
  private:
    CSystem* system;
    u32 first, last;
  };

  // Shared by mapped-device dispatch and DMA; not part of saved guest state.
  mutable std::recursive_mutex device_bus_mutex;

protected:
  /// Keep the legacy statefile layout for CPU reservations and Tsunami registers.
  struct SSys_state
  {
    // Snapshot mirrors, refreshed by SaveState with CPUs stopped.
    std::atomic<int> cpu_lock_flags;
    u64 cpu_lock_address[4];

    /**
   * TIGbus state data
   *
   * More details in: HRM, 6.3; T64. Detailed information is hard to find...
   *
   * The TIGbus (TTL Integrated Glue Logic) is the interface between the chipset and
   * the interrupt controller, flash ROM, and possibly some other system components.
   **/
    struct SSys_tig
    {
      u8  FwWrite;
      u8  HaltA;
      u8  HaltB;
      u8  ModInfo;
      u8  ipcr[5];  /* ipcr0-4 @ a00 thru b00: PAL MP-restart park/release */
    } tig;

    /**
   * CCHIP state data
   *
   * More details in: HRM, 1.2.1.
   *
   * The 21274-C1 Cchip (controller chip) is the heart of the ES40's Typhoon chipset. It
   * interfaces directly with the CPU's through the System address ports, it issues
   * controls to the Dchips (data slice chips) and Pchips (peripheral interface chips)
   * using the Dchip control ports, and the CAPbus (C-And-P-chip bus). It controls memory
   * using the DRAM command and address ports. It also controls the TIGbus.
   **/
    struct SSys_cchip
    {

      /**
     * DIM: Device Interrupt Mask Registers.
     *
     * These mask registers control which interrupts are allowed to go through to the
     * CPUs. No interrupt in DRIR will get through to the masked interrupt registers (and on
     * to interrupt the CPUs) unless the corresponding mask bit is set in DIMn. All bits are initialized
     * to 0 at reset.
     **/
      u64 dim[4];

      /**
     * DRIR: Device Raw Interrupt Request Register.
     *
     * DRIR indicates which of the 64 possible device interrupts is asserted.
     *
     * \code
     * +---------+---------+---------+------+-------------------------------------+
     * | Field   | Bits    | Type    | Init | Description                         |
     * +---------+---------+---------+------+-------------------------------------+
     * | ERR     | <63:58> | RO      | 0    | IRQ0 error interrupts               |
     * |         |         |         |      |    <63> Chip detected MISC<NXM>     |
     * |         |         |         |      |    <62> hookup to Pchip0 error      |
     * |         |         |         |      |    <61> hookup to Pchip1 errror     |
     * +---------+---------+---------+------+-------------------------------------+
     * | RES     | <57:56> | RO      | 0    | Reserved                            |
     * +---------+---------+---------+------+-------------------------------------+
     * | DEV     | <55:0>  | RO      | 0    | PCI interrupts pending to the CPU   |
     * +---------+---------+---------+------+-------------------------------------+
     * \endcode
     *
     * Combined with DIM[n] to form DIR[n]:
     *
     * DIR: Device Interrupt Request Registers.
     *
     * These registers indicate which interrupts are pending to the CPUs. If a raw request
     * bit is set and the corresponding mask bit is set, then the corresponding bit in this register
     * will be set and the appropriate CPU will be interrupted.
     **/
      u64 drir;

      /**
     * Miscellaneous Register (MISC - RW).
     *
     * +---------+---------+---------+------+-------------------------------------+
     * | Field   | Bits    | Type    | Init | Description                         |
     * +---------+---------+---------+------+-------------------------------------+
     * | RES     | <63:44> | MBZ,RAZ | 0    | Reserved.                           |
     * | DEVSUP  | <43:40> | WO      | 0    | Suppress IRQ1 interrupts to the CPU |
     * |         |         |         |      | corresponding to a 1 in this field  |
     * |         |         |         |      | until the interrupt polling machine |
     * |         |         |         |      | has completed a poll of all PCI     |
     * |         |         |         |      | devices.                            |
     * +---------+---------+---------+------+-------------------------------------+
     * | REV     | <39:32> | RO      | 8    | Latest revision of Cchip            |
     * +---------+---------+---------+------+-------------------------------------+
     * | NXS     | <31:29> | RO      | 0    | NXM source - Device that caused NXM |
     * |         |         |         |      | - UNPREDICTABLE if NXM is not set.  |
     * |         |         |         |      |   Value Source                      |
     * |         |         |         |      |   0..3  CPU 0..3                    |
     * |         |         |         |      |   4..5  Pchip 0..1                  |
     * +---------+---------+---------+------+-------------------------------------+
     * | NXM     | <28>    | R,W1C   | 0    | Nonexistent memory address detected.|
     * |         |         |         |      | Sets DRIR<63> and locks the NXS     |
     * |         |         |         |      | field until it is cleared.          |
     * +---------+---------+---------+------+-------------------------------------+
     * | RES     | <27:25> | MBZ,RAZ | 0    | Reserved.                           |
     * +---------+---------+---------+------+-------------------------------------+
     * | ACL     | <24>    | WO      | 0    | Arbitration clear - writing a 1 to  |
     * |         |         |         |      | this bit clears ABT and ABW fields. |
     * +---------+---------+---------+------+-------------------------------------+
     * | ABT     | <23:20> | R,W1S   | 0    | Arbitration try - writing a 1 to    |
     * |         |         |         |      | these bits sets them.               |
     * +---------+---------+---------+------+-------------------------------------+
     * | ABW     | <19:16> | R,W1S   | 0    | Arbitration won - writing a 1 to    |
     * |         |         |         |      | these bits sets them unless one is  |
     * |         |         |         |      | already set, in which case the      |
     * |         |         |         |      | write is ignored.                   |
     * +---------+---------+---------+------+-------------------------------------+
     * | IPREQ   | <15:12> | WO      | 0    | Interprocessor interrupt request -  |
     * |         |         |         |      | write a 1 to the bit corresponding  |
     * |         |         |         |      | to the CPU you want to interrupt.   |
     * |         |         |         |      | Writing a 1 here sets the corres-   |
     * |         |         |         |      | ponding bit in IPINTR.              |
     * +---------+---------+---------+------+-------------------------------------+
     * | IPINTR  | <11:8>  | R,W1C   | 0    | Interprocessor interrupt pending -  |
     * |         |         |         |      | one bit per CPU. Pin irq<3> is      |
     * |         |         |         |      | asserted to the CPU corresponding   |
     * |         |         |         |      | to a 1 in this field.               |
     * +---------+---------+---------+------+-------------------------------------+
     * | ITINTR  | <7:4>   | R,W1C   | 0    | Interval timer interrupt pending -  |
     * |         |         |         |      | one bit per CPU. Pin irq<2> is      |
     * |         |         |         |      | asserted to the CPU corresponding   |
     * |         |         |         |      | to a 1 in this field.               |
     * +---------+---------+---------+------+-------------------------------------+
     * | RES     | <3:2>   | MBZ,RAZ | 0    | Reserved.                           |
     * +---------+---------+---------+------+-------------------------------------+
     * | CPUID   | <1:0>   | RO      |      | ID of the CPU performing the read.  |
     * +---------+---------+---------+------+-------------------------------------+
     * \endcode
     **/
      u64 misc;
      u64 csc;
    } cchip;

    /**
   * DCHIP state data
   *
   * More details in: HRM, 1.2.2.
   *
   * The ES40 contains eight 21274-D1 Dchips (data slice chips). Each Dchip is
   * responsible for handling 8 bits of the 64-bit data bus (in the ES40, other configurations
   * using less Dchips are possible). Each Dchip interfaces with the Cchip for control,
   * with each of the Pchips, with each of the CPU's and with each of the DRAM arrays.
   **/
    struct SSys_dchip
    {
      u8  drev;
      u8  dsc;
      u8  dsc2;
      u8  str;
    } dchip;

    /**
   * PCHIP state data
   *
   * More details in: HRM, 1.2.3.
   *
   * The ES40 contains two 21272-P1 Pchips (peripheral interface chips). Each Pchip
   * controls one 64-bit PCI bus, and interfaces it to the Cchip and the Dchips.
   *
   * On PIO transfers from the CPU's (or PTP transfers from the other PCI bus), the Pchip
   * acts as bus master on the PCI bus.
   *
   * On DMA or PTP transfers from a PCI device, the Pchip acts as target on the PCI bus.
   * To determine on which addresses to respond, each Pchip contains 4 DMA/PTP windows,
   * that support both direct mapped and scatter-gather DMA/PTP memory access.
   **/
    struct SSys_pchip
    {
      u64 plat;
      u64 perr;
      u64 perrmask;
      u64 pctl;
      u64 wsba[4];
      u64 wsm[4];
      u64 tba[4];
    } pchip[2];

  } state{};

private:
  void* memory;

  //    void * memmap;
  int                   iNumComponents;
  std::vector<CSystemComponent*> acComponents;
  std::unordered_map<unsigned, CISABus*> isa_buses;
  TurboChannel* tc_bus = nullptr;
  std::unique_ptr<QmpInput> qmp_input;
#if defined(_WIN32) && !defined(IDB)
  std::unique_ptr<CResumeFile> pending_resume;
#endif
  std::atomic<RunState> m_run_state{ RunState::Prelaunch };
#if defined(IDB)
  bool m_debug_running = false;
#endif
  int                   iNumMemories;
  std::vector<std::unique_ptr<SMemoryUser>> asMemories;
  // Startup permission only; not an emulated register or saved guest state.
  bool graphics_multihead = false;
  // Decode diagnostic policy
  bool stop_on_decode_conflict = false;
  // Emulator continuation for a shared read whose claimants disagree.
  // Not PCI spec, it's undefined there. 
  enum class SharedReadPolicy { Stop, Claimant, And, Or };
  SharedReadPolicy shared_read_policy = SharedReadPolicy::Stop;
  int shared_read_hose = -1;
  int shared_read_device = -1;
  std::unordered_map<std::string, u64> shared_event_counts;
  // Recent mapped PIO accesses, printed when an overlap stops or disagrees.
  struct SPioTrace { u64 address; u64 data; int dsize; int claims; bool write; };
  static constexpr int kPioTraceSize = 64;
  SPioTrace pio_trace[kPioTraceSize] = {};
  unsigned pio_trace_next = 0;
  void print_pio_trace() const;

  class CAlphaCPU* acCPUs[kMaxCPUs];

  CConfigurator* myCfg;

  int                   iSingleStep;

#if defined(IDB)
  int                   iSSCycles;
#endif
};

extern CSystem* theSystem;

#endif // !defined(INCLUDED_SYSTEM_H)
