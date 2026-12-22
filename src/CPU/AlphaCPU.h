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
  * Contains the definitions for the emulated DecChip 21264CB EV68 Alpha processor.
  *
  * $Id$
  *
  * X-1.59       Camiel Vanderhoeven                             12-JUN-2008
  *   a) Support to keep secondary CPUs waiting until activated from primary.
  *   b) Support for last written and last read memory locations.
  *
  * X-1.58       Camiel Vanderhoeven                             31-MAY-2008
  *      Changes to include parts of Poco.
  *
  * X-1.57       Camiel Vanderhoeven                             24-MAR-2008
  *      Comments.
  *
  * X-1.56       Camiel Vanderhoeven                             14-MAR-2008
  *      Formatting.
  *
  * X-1.55       Camiel Vanderhoeven                             14-MAR-2008
  *   1. More meaningful exceptions replace throwing (int) 1.
  *   2. U64 macro replaces X64 macro.
  *
  * X-1.54       Camiel Vanderhoeven                             13-MAR-2008
  *      Create init(), start_threads() and stop_threads() functions.
  *
  * X-1.53       Camiel Vanderhoeven                             11-MAR-2008
  *      Named, debuggable mutexes.
  *
  * X-1.52       Camiel Vanderhoeven                             05-MAR-2008
  *      Multi-threading version.
  *
  * X-1.51       Brian Wheeler                                   29-FEB-2008
  *      Add BREAKPOINT INSTRUCTION command to IDB.
  *
  * X-1.50       Camiel Vanderhoeven                             08-FEB-2008
  *      Show originating device name on memory errors.
  *
  * X-1.49       Camiel Vanderhoeven                             01-FEB-2008
  *      Avoid unnecessary shift-operations to calculate constant values.
  *
  * X-1.48       Camiel Vanderhoeven                             30-JAN-2008
  *      Always use set_pc or add_pc to change the program counter.
  *
  * X-1.47       Camiel Vanderhoeven                             30-JAN-2008
  *      Remember number of instructions left in current memory page, so
  *      that the translation-buffer doens't need to be consulted on every
  *      instruction fetch when the Icache is disabled.
  *
  * X-1.46       Camiel Vanderhoeven                             29-JAN-2008
  *      Cleanup.
  *
  * X-1.45       Camiel Vanderhoeven                             29-JAN-2008
  *      Remember separate last found translation-buffer entries for read
  *      and write operations. This should help with memory copy operations.
  *
  * X-1.44       Camiel Vanderhoeven                             28-JAN-2008
  *      Better floating-point exception handling.
  *
  * X-1.43       Camiel Vanderhoeven                             27-JAN-2008
  *      Comments.
  *
  * X-1.40       Camiel Vanderhoeven                             27-JAN-2008
  *      Minor floating-point improvements.
  *
  * X-1.39       Camiel Vanderhoeven                             25-JAN-2008
  *      Added option to disable the icache.
  *
  * X-1.37       Camiel Vanderhoeven                             21-JAN-2008
  *      Moved some macro's to cpu_defs.h; implement new floating-point code.
  *
  * X-1.36       Camiel Vanderhoeven                             19-JAN-2008
  *      Run CPU in a separate thread if CPU_THREADS is defined.
  *      NOTA BENE: This is very experimental, and has several problems.
  *
  * X-1.35       Camiel Vanderhoeven                             18-JAN-2008
  *      Comments.
  *
  * X-1.34       Camiel Vanderhoeven                             18-JAN-2008
  *      Process device interrupts after a 100-cpu-cycle delay.
  *
  * X-1.33       Camiel Vanderhoeven                             08-JAN-2008
  *      Removed last references to IDE disk read SRM replacement.
  *
  * X-1.32       Camiel Vanderhoeven                             02-JAN-2008
  *      Endianess fix.
  *
  * X-1.31       Camiel Vanderhoeven                             02-JAN-2008
  *      Comments. Undid part of last change because of performance impact.
  *
  * X-1.30       Camiel Vanderhoeven                             29-DEC-2007
  *      Avoid referencing uninitialized data.
  *
  * X-1.29       Camiel Vanderhoeven                             17-DEC-2007
  *      SaveState file format 2.1
  *
  * X-1.28       Camiel Vanderhoeven                             10-DEC-2007
  *      Use configurator.
  *
  * X-1.27       Camiel Vanderhoeven                             2-DEC-2007
  *      Changed the way translation buffers work, the way interrupts work,
  *      added vmspal routines.
  *
  * X-1.26       Brian Wheeler                                   1-DEC-2007
  *      Added support for instruction counting, underlined lines in
  *      listings, corrected some unsigned/signed issues.
  *
  * X-1.25	    Brian Wheeler    				                22-NOV-2007
  *	Added set_r and set_f for LOADREG and LOADFPREG debugger commands.
  *
  * X-1.24       Camiel Vanderhoeven                             06-NOV-2007
  *      Performance improvements to ICACHE: last result is kept; cache
  *      lines are larger (512 DWORDS in stead of 16 DWORDS), cache size is
  *      configurable (both number of cache lines and size of each cache
  *      line), memcpy is used to move memory into the ICACHE.
  *      CAVEAT: ICACHE can only be filled from memory (not from I/O).
  *
  * X-1.23       Eduardo Marcelo Ferrat                          31-OCT-2007
  *      Disable SRM replacement routines.
  *
  * X-1.22       Camiel Vanderhoeven                             17-APR-2007
  *      Give ASM bit a value (true) for PALmode Icache entries.
  *
  * X-1.21       Camiel Vanderhoeven                             11-APR-2007
  *      Moved all data that should be saved to a state file to a structure
  *      "state".
  *
  * X-1.20	Camiel Vanderhoeven				7-APR-2007
  *	Added get_hwpcb;
  *
  * X-1.19	Camiel Vanderhoeven				5-APR-2007
  *	Fixed X-1.14. The virtual address was returned instead of the
  *	physical one!
  *
  * X-1.18       Camiel Vanderhoeven                             31-MAR-2007
  *      Added old changelog comments.
  *
  * X-1.17	Camiel Vanderhoeven				18-MAR-2007
  *   	Removed pointles comparison (v_prbr > 0).
  *
  * X-1.16	Camiel Vanderhoeven				14-MAR-2007
  *	bListing removed.
  *
  * X-1.15	Camiel Vanderhoeven				12-MAR-2007
  *   a)	Added possibility to retrieve physical address of current instruction.
  *   b) Added member function get_pal_base.
  *
  * X-1.14	Camiel Vanderhoeven				9-MAR-2007
  *	Try to translate a virtual PRBR value to a physical one in get_prbr.
  *
  * X-1.13	Camiel Vanderhoeven				8-MAR-2007
  *	va_form now takes a boolean argument bIBOX to determine which ASN
  *	and VPTB to use.
  *
  * X-1.12	Camiel Vanderhoeven				7-MAR-2007
  *	Added get_tb, get_asn and get_spe functions.
  *
  * X-1.11	Camiel Vanderhoeven				22-FEB-2007
  *	Add ASM bit to the instruction cache & corresponding functions.
  *
  * X-1.10	Camiel Vanderhoeven				18-FEB-2007
  *	Add get_f function.
  *
  * X-1.9        Camiel Vanderhoeven                             16-FEB-2007
  *   a) Added CAlphaCPU::listing.
  *   b) CAlphaCPU::DoClock now returns a value.
  *
  * X-1.8        Camiel Vanderhoeven                             12-FEB-2007
  *	Added get_r and get_prbr functions as inlines.
  *
  * X-1.7        Camiel Vanderhoeven                             12-FEB-2007
  *	Added inline functions to get and update the program counter (pc).
  *
  * X-1.6	Camiel Vanderhoeven				12-FEB-2007
  *	Added comments.
  *
  * X-1.5        Camiel Vanderhoeven                             9-FEB-2007
  *	Added comments.
  *
  * X-1.4        Camiel Vanderhoeven                             9-FEB-2007
  *      Moved debugging flags (booleans) to TraceEngine.
  *
  * X-1.3	Camiel Vanderhoeven				7-FEB-2007
  *	Added comments.
  *
  * X-1.2        Brian Wheeler                                   3-FEB-2007
  *      Formatting.
  *
  * X-1.1        Camiel Vanderhoeven                             19-JAN-2007
  *      Initial version in CVS.
  **/
#if !defined(INCLUDED_ALPHACPU_H)
#define INCLUDED_ALPHACPU_H

#include <atomic>
#include <mutex>
#include <thread>
#include "base/HostWakeEvent.h"
#include "idle_detect.h"
#include <chrono>

#include "emu/SystemComponent.h"
#include "system/System.h"
#include "cpu_defs.h"
#include "AlphaCPUProfile.h"
#include "EV4/Ev4ArithmeticTrap.h"
#include "EV4/Ev4Bcache.h"
#include "EV4/Ev4Dcache.h"
#include "EV4/Ev4IPR.h"
class CJitEngine;   // JIT block-cache engine (ES40_JIT builds)

  /// Number of entries in the Instruction Cache
#define ICACHE_ENTRIES    1024
// Size of Instruction Cache entries in DWORDS (instructions)
#define ICACHE_LINE_SIZE  512
/** These bits should match to have an Instruction Cache hit.
    This includes bit 0, because it indicates PALmode . */
#define ICACHE_MATCH_MASK (u64) (U64(0x1) - (ICACHE_LINE_SIZE * 4))
    /// DWORD (instruction) number of an address in an ICache entry.
#define ICACHE_INDEX_MASK (u64) (ICACHE_LINE_SIZE - U64(0x1))
/// Byte numer of an address in an ICache entry.
#define ICACHE_BYTE_MASK  (u64) (ICACHE_INDEX_MASK << 2)
/// EV68CB/EV68DC HRM 2.1.1.3 and 2.1.6.4: 128 entries in each ITB/DTB.
#define TB_ENTRIES        1024   // software TB; the architecture never exposes its size, more entries = fewer PAL miss handlers

/**
 * \brief Emulated CPU.
 *
 * The CPU emulated is the DECchip 21264CB Alpha Processor (EV68).
 *
 * Documentation consulted:
 *  - Alpha 21264/EV68CB and 21264/EV68DC Microprocessor Hardware Reference Manual [HRM] (http://download.majix.org/dec/21264ev68cb_ev68dc_hrm.pdf)
 *  - DS-0026A-TE: Alpha 21264B Microprocessor Hardware Reference Manual [HRM] (http://ftp.digital.com/pub/Digital/info/semiconductor/literature/21264hrm.pdf)
 *  - Alpha Architecture Reference Manual, fourth edition [ARM] (http://download.majix.org/dec/alpha_arch_ref.pdf)
 *	.
 **/
class CAlphaCPU : public CSystemComponent, public CRunnable
{
  friend class AlphaCPUAlignmentTest;
  friend class Ev68IPR;
  friend class Ev68PALCompatibility;
  friend class Ev68PALAccess;
  friend class Ev68RegisterBank;
  friend class Ev68MMU;
  friend class Ev68Interrupt;
  friend class Ev68ArithmeticTrap;
  friend void ev4_report_arithmetic_trap(CAlphaCPU&, u64, u32, AlphaArithmeticTrapKind);
  friend class Ev68FPStart;
  friend bool alpha_cycle_counter_enabled(const CAlphaCPU& cpu);
  friend std::uint64_t alpha_read_cycle_counter(const CAlphaCPU& cpu);
  friend class Ev68Idle;
  friend class Ev68Reset;
  friend class Ev68CPUState;
  friend void ev4_capture_ipr_state(const CAlphaCPU&, u64*);
  friend void ev4_restore_ipr_state(CAlphaCPU&, const u64*);
  friend u32 ev4_capture_memory_state(const CAlphaCPU&);
  friend void ev4_replay_memory_state(CAlphaCPU&, u32);
  friend class Ev68InstructionFetch;
  friend class Ev4InstructionFetch;
  friend constexpr AlphaCPUProfile ev4_cpu_profile();
  friend u64 ev4_read_ipr(CAlphaCPU& cpu, u32 instruction);
  friend void ev4_write_ipr(CAlphaCPU& cpu, u32 instruction, u64 value, AlphaIPRWriteContext context);
  friend int ev4_memory_fault(CAlphaCPU&, u64, int, u32, unsigned, AlphaPALException);
public:
  void          flush_icache_asm();
  virtual int   SaveState(FILE* f);
  virtual int   RestoreState(FILE* f);
  void          irq_h(int number, bool assert, int delay);
  void          kick_int_if_pending();
  void          idle_nap(bool detected = false);
  void          wake_idle() { m_idle_wake.notify(); }
  enum class TickHold { Ticked, Expired, Doorbell };
  u64           tick_next_gap_ns(u64 period_ns);   // draws the modulated repay gap for the next fire
  TickHold      tick_hold(u64 period_ns);   // instruction-paced envelope full: wait for the wall-clock tick (jit_run)
  int           get_cpuid();
  void          flush_icache();

  virtual void  run();    // Thread entry point
  void          execute();
  void          release_threads();
  // Write-DPC watch flag; bit 3 does not overlap the scalar alignment bits.
  static constexpr u64 kDpcLLWatchTag = U64(8);
  u64           write_dpc_tag(u64 virt_page, u64 phys) const;
  void          promote_write_dpc_page(u64 phys); // caller holds System's execution freeze

  void          set_PAL_BASE(u64 pb);
  virtual void  check_state();
  CAlphaCPU(CConfigurator* cfg, CSystem* system, const AlphaCPUProfile& profile);
  const AlphaCPUProfile& get_profile() const { return m_profile; }
  virtual       ~CAlphaCPU();
  u64           get_r(int i, bool translate);
  u64           get_f(int i);
  void          set_r(int reg, u64 val);
  void          set_f(int reg, u64 val);
  void          dump_registers() const;
  u64           get_prbr(void);
  u64           get_hwpcb(void);
  u64           get_pc();
  u64           get_pal_base();
  void          ev4_clock_interrupt(unsigned irq, std::chrono::steady_clock::time_point edge, unsigned hz);
  void          ev4_bus_error(u64 address, bool write, unsigned tag_errors = 0);
  void          ev4_fill_error(u64 address, u16 syndrome, bool corrected);

  void          enable_icache();
  void          restore_icache();

#ifdef ES40_JIT
  void          jit_step(int budget);   // Profile-selected execution batch for main-thread callers (LoadROM).
#endif

  bool          get_waiting() { return state.wait_for_start; };
  void          stop_waiting() { state.wait_for_start = false; };
  u64           get_icount() { return state.instruction_count; };
#ifdef IDB
  u64           get_current_pc_physical();
  u64           get_instruction_count();
  u32           get_last_instruction();
  u64           get_last_read_loc() { return last_read_loc; }
  u64           get_last_write_loc() { return last_write_loc; }
#endif
  u64           get_clean_pc();
  void          next_pc();
  void          set_pc(u64 p_pc);
  void          add_pc(u64 a_pc);

  u64           get_speed() { return cpu_hz; };

#if defined(IDB)
  void          listing(u64 from, u64 to);
  void          listing(u64 from, u64 to, u64 mark);
#endif
  int           virt2phys(u64 virt, u64* phys, int flags, bool* asm_bit, u32 instruction);

  virtual void  init();
  virtual void  start_threads();
  virtual void  stop_threads();
  void ResetForSystemReset();
  void refresh_ram_mapping();
private:
  u64 read_ipr(u32 instruction, AlphaIPRReadDescriptor descriptor, u64 issue);
  void write_pal_temp(unsigned slot, u64 value, u64 issue);
  void write_ipr(u32 instruction, u64 value, AlphaIPRWriteContext context);
  void set_current_mode(u32 mode, AlphaIPRWriteContext context);
  void set_cycle_counter(u32 counter, bool enabled);
  AlphaPALAccessContext pal_access_context() const;
  bool pal_hardware_instruction_valid(u32 instruction) const;

  // Family PAL rules are immutable and live outside the saved CPU state.
  AlphaPALExceptionEntry pal_exception_entry(AlphaPALException reason, u64 pc) const;
  u64 pal_exception_offset(AlphaPALException reason) const;
  void enter_pal_exception(const AlphaPALExceptionEntry& entry);
  void enter_unaligned_exception();
  void enter_native_call_pal(u32 function);
  bool handle_call_pal_override(u32 function);
  bool handle_call_pal_compatibility(u32 function);
  bool instruction_pacing_enabled() const;

  // Immutable for the CPU lifetime; deliberately outside the saved state.
  const AlphaCPUProfile m_profile;
  CThread* myThread = nullptr;
  CSemaphore mySemaphore;
  CHostWakeEvent m_idle_wake;  // Host scheduling only; outside saved/model state.
  std::atomic<bool> StopThread{false};
  void service_interval_timer(std::chrono::steady_clock::time_point now);
  void count_down_irq_timers(int step);

  void            instruction_fetch_event(AlphaInstructionFetchEvent event);
  int             fetch_instruction(u32* instruction);
  AlphaInstructionMapping probe_instruction_source(u64 pc);
  bool            peek_cached_instruction(u32* instruction) const;
  bool            instruction_source_matches(u64 start_pc, u32 count) const;
  bool            instruction_source_can_chain(u64 target) const;
  AlphaInstructionSource instruction_sources();
  int             FindTBEntry(u64 virt, int flags, int asn);
  int             initiate_acv_fault(u64 virt, int flags, u32 instruction);
  void            add_tb(u64 virt, u64 pte_phys, u64 pte_flags, int flags, int asn);
  void            itb_mapping_changed();
  void            ev4_write_itb_pte(u64 value);
  void            ev4_write_dtb_pte(u64 value);
  void            ev4_set_dtb_pointer(int next);
  int             ev4_advance_dtb_pointer();
  void            note_dtb_hit(int slot);
  void            ev4_latch_itb_pte();
  unsigned        ev4_advance_itb_pointer();
  void            tbia(int flags);
  void            tbiap(int flags);
  void            tbis(u64 virt, int flags, int asn);
  void            tbis_d(u64 virt, int asn);

  /* Floating Point routines */
  u64             ieee_lds(u32 op);
  u32             ieee_sts(u64 op);
  u64             ieee_cvtst(u64 op, u32 ins);
  u64             ieee_cvtts(u64 op, u32 ins);
  s32             ieee_fcmp(u64 s1, u64 s2, u32 ins, u32 trap_nan);
  u64             ieee_cvtif(u64 val, u32 ins, u32 dp);
  u64             ieee_cvtfi(u64 op, u32 ins);
  u64             ieee_fadd(u64 s1, u64 s2, u32 ins, u32 dp, bool sub);
  u64             ieee_fmul(u64 s1, u64 s2, u32 ins, u32 dp);
  u64             ieee_fdiv(u64 s1, u64 s2, u32 ins, u32 dp);
  u64             ieee_sqrt(u64 op, u32 ins, u32 dp);
  bool            ieee_denormal_input_zero(u32 ins) const;
  int             ieee_unpack(u64 op, UFP* r, u32 ins);
  void            ieee_norm(UFP* r);
  u64             ieee_rpack(UFP* r, u32 ins, u32 dp, bool report_inexact = true);
  void            ieee_trap(u64 trap, u32 instenb, AlphaIEEETrapMasking masking, u32 ins);
  u64             vax_ldf(u32 op);
  u64             vax_ldg(u64 op);
  u32             vax_stf(u64 op);
  u64             vax_stg(u64 op);
  void            vax_trap(u64 mask, u32 ins);
  void            vax_unpack(u64 op, UFP* r, u32 ins);
  void            vax_unpack_d(u64 op, UFP* r, u32 ins);
  void            vax_norm(UFP* r);
  u64             vax_rpack(UFP* r, u32 ins, u32 dp);
  u64             vax_rpack_d(UFP* r, u32 ins);
  int             vax_fcmp(u64 s1, u64 s2, u32 ins);
  u64             vax_cvtif(u64 val, u32 ins, u32 dp);
  u64             vax_cvtfi(u64 op, u32 ins);
  u64             vax_fadd(u64 s1, u64 s2, u32 ins, u32 dp, bool sub);
  u64             vax_fmul(u64 s1, u64 s2, u32 ins, u32 dp);
  u64             vax_fdiv(u64 s1, u64 s2, u32 ins, u32 dp);
  u64             vax_sqrt(u64 op, u32 ins, u32 dp);

  /* VMS PALcode call: */
  void            vmspal_call_cflush();
  void            vmspal_call_draina();
  void            vmspal_call_ldqp();
  void            vmspal_call_stqp();
  void            vmspal_call_swpctx();
  void            vmspal_call_mfpr_asn();
  void            vmspal_call_mtpr_asten();
  void            vmspal_call_mtpr_astsr();
  void            vmspal_call_cserve();
  void            vmspal_call_mfpr_fen();
  void            vmspal_call_mtpr_fen();
  void            vmspal_call_mfpr_ipl();
  void            vmspal_call_mtpr_ipl();
  void            vmspal_call_mfpr_mces();
  void            vmspal_call_mtpr_mces();
  void            vmspal_call_mfpr_pcbb();
  void            vmspal_call_mfpr_prbr();
  void            vmspal_call_mtpr_prbr();
  void            vmspal_call_mfpr_ptbr();
  void            vmspal_call_mfpr_scbb();
  void            vmspal_call_mtpr_scbb();
  void            vmspal_call_mtpr_sirr();
  void            vmspal_call_mfpr_sisr();
  void            vmspal_call_mfpr_tbchk();
  void            vmspal_call_mtpr_tbia();
  void            vmspal_call_mtpr_tbiap();
  void            vmspal_call_mtpr_tbis();
  void            vmspal_call_mfpr_esp();
  void            vmspal_call_mtpr_esp();
  void            vmspal_call_mfpr_ssp();
  void            vmspal_call_mtpr_ssp();
  void            vmspal_call_mfpr_usp();
  void            vmspal_call_mtpr_usp();
  void            vmspal_call_mtpr_tbisd();
  void            vmspal_call_mtpr_tbisi();
  void            vmspal_call_mfpr_asten();
  void            vmspal_call_mfpr_astsr();
  void            vmspal_call_mfpr_vptb();
  void            vmspal_call_mtpr_datfx();
  void            vmspal_call_wtint();
  void            vmspal_call_mfpr_whami();
  void            vmspal_call_imb();
  void            vmspal_call_prober();
  void            vmspal_call_probew();
  void            vmspal_call_rd_ps();
  int             vmspal_call_rei();
  void            vmspal_call_swasten();
  void            vmspal_call_wr_ps_sw();
  void            vmspal_call_rscc();
  void            vmspal_call_read_unq();
  void            vmspal_call_write_unq();

  /* VMS PALcode entry: */
  int             vmspal_ent_dtbm_double_3(int flags);
  int             vmspal_ent_dtbm_single(int flags);
  int             vmspal_ent_itbm(int flags);
  int             vmspal_ent_iacv(int flags);
  int             vmspal_ent_dfault(int flags);
  int             vmspal_ent_ext_int(class Tsunami& board, int ei);
  int             vmspal_ent_sw_int(int si);
  int             vmspal_ent_ast_int(int ast);

  /* VMS PALcode internal: */
  int             vmspal_int_initiate_exception();
  int             vmspal_int_initiate_interrupt();
  int             vmspal_int_kernel_stack_not_valid();

  // New FP helpers.....
  bool fp_enabled() const;
  bool fp_start();
  void write_fpcr_arch(u64 arch_val);
  u64  read_fpcr_arch() const;
  void record_cvtql_overflow();

  bool            icache_enabled;
  bool            vmspal_lle_enabled;
  bool            exit_on_pal_halt = false;

  // ... ... ...
  u64                                   cc_large;
  u64                                   start_icount;
  u64                                   start_cc;
  std::chrono::steady_clock::time_point start_time;
  u64                                   prev_icount;
  u64                                   prev_cc;
  u64                                   prev_time;
  u64                                   cc_per_instruction;
  u64                                   cpu_hz;

  // Wall-clock-paced Cchip interval timer (b_irq<2>).  CPU 0 fires once
  // per period as it passes batch-flush boundaries.  Avoids cross-thread
  // edge coalescing seen with AliM1543C-thread firing.  next_timer_fire is
  // the count-preserving schedule (+= period per fire); tick_last_fire paces
  // catch-up so backlog repays at no more than 2x the nominal rate.
  std::chrono::steady_clock::time_point next_timer_fire;
  std::chrono::steady_clock::time_point tick_last_fire;
  u32                                   tick_pace_lcg = 0x9e3779b9; // noise term of the catch-up gap modulation (see timer fire in jit_run/execute)
  u32                                   tick_fire_idx = 0;          // triangle-wave phase of the catch-up gap modulation
  u64                                   tick_gap_ns = 0;            // min spacing after tick_last_fire for the next fire (0 = first fire immediate)
  u64                                   tick_last_icount = 0;       // instruction_count when this CPU last observed an interval tick (instruction-paced cap)
  u32                                   tick_seen_seq = 0;          // last CSystem tick sequence this CPU observed
  u64                                   m_max_instr_per_tick = 0;   // config timer.max_instr_per_tick (0 = off); see jit_run timer

  // CALL_PAL WTINT idle nap: enabled by the cpu config, announced once
  bool                                  idle_nap_enabled = false;
  bool                                  m_unaligned_fixup = false;   // cpu.unaligned_fixup: do misaligned LD/ST in place instead of trapping to PAL UNALIGN
  u32                                   idle_nap_poll_us = 100; // portable wait fallback check interval, us
  // Host-side idle detection (idle_detect cfg). See idle_detect.h.
  int                                   idle_rule = RULE_NONE;   // EIdleRule, from idle_detect
  u32                                   idle_spin_count = 2;      // consecutive hits before napping
  u64                                   idle_pc_lo = 0;           // optional [lo, hi) sample window
  u64                                   idle_pc_hi = 0;           // 0 = no window
  u32                                   idle_mp_nap_us = 0;       // detected-idle nap length on SMP guests, 0 = off
  bool                                  idle_mp_wake = false;     // SMP naps until another CPU stores to a polled line
  bool                                  idle_detect_debug = false; // print rejected idle candidates
  // idle_detect_debug statistics, printed and cleared every 10 s.
  struct { u64 samples, kernel, decided, naps, slept_ns, cut_int, late, woke; const char* why; } m_idle_stat = {};
  std::chrono::steady_clock::time_point m_idle_stat_next{};
  u64                                   idle_spin_min_instr = 0;  // a dispatch must have run at least this many
  u64                                   m_spin_ic = 0;            // instruction count at that dispatch
  u32                                   m_spin_hits = 0;
  // Working set of consecutive samples meeting the instruction threshold.
  static const int                      kSpinSetMax = 8;
  u64                                   m_spin_set[kSpinSetMax] = { 0 };
  u8                                    m_spin_loop[kSpinSetMax] = { 0 };  // EIdleLoop verdict per entry
  int                                   m_spin_set_n = 0;
  bool                                  m_idle_armed = false;     // CSystem idle watch armed by this CPU
  u64                                  m_spin_engaged[8] = { 0 };  // PCs already reported as napping
  int                                   m_spin_engaged_n = 0;
  u64                                   m_spin_rejected[64] = { 0 }; // PCs already reported as rejected
  int                                   m_spin_rejected_n = 0;
  u64                                   m_spin_traced[16] = { 0 };   // PCs already reported by idle_mp_wake, | 2 if not watched
  int                                   m_spin_traced_n = 0;
  // Interrupt enables last sampled in user mode (IPL 0 under OSF).
  bool                                  m_ipl0_ier_known = false;
  int                                   m_ipl0_eien = 0;
  int                                   m_ipl0_sien = 0;
  bool                                  idle_announced = false;
  void reset_idle_detector();
  void load_idle_config();
  void idle_detect_sample(u64 start_virt, const AlphaInstructionSource& sources);
  bool idle_load_ram(u64 va, int bytes, u64* value, u64* phys);

  bool cycle_counter_enabled() const
  {
    const auto enabled = m_profile.cycle_counter.enabled;
    return enabled && enabled(*this);
  }

  // Wall-clock RPCC: state.cc advances by real elapsed time * cpu_hz so it tracks the configured
  // CPU frequency regardless of how fast/bursty the JIT runs. This is the last sync timestamp;
  // the delta since it (when enabled) is added to state.cc at each sync point, then it's reset to now.
  std::chrono::steady_clock::time_point cc_last_sync;
  u64                                   cc_wall_remainder = 0; // fractional cycle numerator, / 1e9

  // Advance the wall-clock cc to now. Called at batch boundaries AND on every guest RPCC read.
  void sync_cc_wallclock()
  {
    const auto now = std::chrono::steady_clock::now();
    if (cc_last_sync > now)
      cc_last_sync = now;
    auto cc_delta = now - cc_last_sync;
    cc_last_sync = now;
    if (cycle_counter_enabled())
    {
      if (cc_delta > std::chrono::seconds(1))   // cap (not drop) odd deltas, as at batch top
        cc_delta = std::chrono::seconds(1);
      const u64 ns = (u64)std::chrono::duration_cast<std::chrono::nanoseconds>(cc_delta).count();
      // Carry sub-cycle precision across frequent syncs.  
      const u64 scaled = ns * cpu_hz + cc_wall_remainder;
      u64 add = scaled / 1000000000ULL;
      cc_wall_remainder = scaled % 1000000000ULL;
      // Repay any rpcc_read floor-borrow by WITHHOLDING wall progress, never by subtracting
      if (cc_borrow)
      {
        const u64 repay = cc_borrow < add ? cc_borrow : add;
        add -= repay;
        cc_borrow -= repay;
      }
      state.cc += add;
    }
  }

  // Transient EV4 clock IRQ timing.
  unsigned cc_irq_mask = 0;
  u64 cc_irq_cycles = 0, cc_irq_instructions = 0, cc_irq_period = 0;

  // RPCC read with a forward-progress guarantee. Real EV6 RPCC advances every cycle
  static constexpr u64 kRpccCollisionStep = 1;
  u64 cc_last_read = 0;
  u64 cc_borrow = 0;
  u64 rpcc_read()
  {
    sync_cc_wallclock();
    if (cycle_counter_enabled() && state.cc <= cc_last_read)
    {
      cc_borrow += cc_last_read + kRpccCollisionStep - state.cc;
      state.cc = cc_last_read + kRpccCollisionStep;
    }
    // Estimate one cycle per instruction to exclude host waits.
    if (cc_irq_mask && state.instruction_count - cc_irq_instructions < cc_irq_period)
    {
      const u64 sampled = cc_irq_cycles + (state.instruction_count - cc_irq_instructions);
      if (sampled < state.cc)
      {
        cc_last_read = sampled > cc_last_read ? sampled : cc_last_read + kRpccCollisionStep;
        return alpha_cycle_counter_value(cc_last_read, state.cc_offset);
      }
    }
    cc_last_read = state.cc;
    const auto read = m_profile.cycle_counter.read;
    return read ? read(*this) : 0;
  }

  // DRAM fast-path cache
  char* dram_ptr;    // Host base of the installed RAM.
  u64    dram_size;   // 1ULL << cSystem->get_memory_bits() — size of DRAM in bytes
  u64    direct_ram_size = 0;
  bool is_ram(u64 phys) const { return phys < direct_ram_size || cSystem->ram_offset(phys) < dram_size; }
  Ev4Bcache m_ev4_bcache;
  Ev4Dcache m_ev4_dcache;
  Ev4BIUDiagnostics m_ev4_biu;
  void configure_ev4_bcache(u64 value);
  void configure_ev4_dcache(u64 value, bool flush = true);
  void update_ev4_cache_limit();
  void note_ev4_dcache_access(bool hit)
  {
    if (!state.ev4_dc_stat_unlocked) return;
    const u64 sample = hit ? Ev4Dcache::dc_hit : 0;
    if ((state.dc_stat & Ev4Dcache::dc_hit) == sample) return;
    state.dc_stat = (state.dc_stat & ~u64(Ev4Dcache::dc_hit)) | sample;
    if (!m_ev4_dcache.active()) update_ev4_cache_limit();
  }
  // Locked accesses sample the primary tag and go to the system bus (21064 HRM 5.3.16, 6.4.10).
  u64 read_locked_physical(u64 phys, int size)
  {
    if (state.ev4_dc_stat_unlocked) note_ev4_dcache_access(m_ev4_dcache.hits(phys) && !cSystem->bypasses_cpu_cache(phys));
    return cSystem->cpu_read_locked(state.iProcNum, phys, size, this);
  }
  u64 store_conditional_physical(u64 phys, int size, u64 value)
  {
    if (state.ev4_dc_stat_unlocked) note_ev4_dcache_access(m_ev4_dcache.hits(phys) && !cSystem->bypasses_cpu_cache(phys));
    return cSystem->cpu_stx_c(state.iProcNum, phys, size, value, this);
  }
  u64 bus_address(u64 phys, bool write = false)
  {
    if (!(m_ev4_bcache.control & 1) || cSystem->bypasses_cpu_cache(phys)) return phys;
    return m_ev4_bcache.probe(phys, is_ram(phys), write, m_ev4_biu.bc_tag_unlocked ? &m_ev4_biu.bc_tag : nullptr);
  }
  u64 read_physical(u64 phys, int size)
  {
    if (phys < direct_ram_size) return dram_read(dram_ptr, phys, size);
    const auto read_ram = [&](u64 address) { return dram_read(dram_ptr, address, size); };
    std::uint64_t value;
    const bool bypass = m_ev4_dcache.active() && cSystem->bypasses_cpu_cache(phys);
    const bool hit = !bypass && m_ev4_dcache.read_hit(phys, size, read_ram, value);
    note_ev4_dcache_access(hit);
    if (hit) return value;
    const u64 bus = bus_address(phys);
    const auto [backing, local] = cSystem->map_ram(bus, this, CSystem::RamAccess::Read);
    if (m_ev4_dcache.active()) m_ev4_dcache.fill(phys, bypass ? UINT64_MAX : backing, dram_size);
    if (local) return dram_read(local, bus, size);
    return backing < dram_size ? read_ram(backing) : cSystem->ReadMem(bus, size, this);
  }
  void write_physical(u64 phys, int size, u64 value)
  {
    if (phys < direct_ram_size) {
      cSystem->cpu_write_ram(phys, size, value);
      return;
    }
    const u64 bus = bus_address(phys, true);
    const auto [backing, local] = cSystem->map_ram(bus, this, CSystem::RamAccess::Write);
    const bool bypass = m_ev4_dcache.active() && cSystem->bypasses_cpu_cache(phys);
    note_ev4_dcache_access(!bypass && m_ev4_dcache.store(phys, backing, size, value));
    if (local)
      dram_write(local, bus, size, value);
    else if (backing < dram_size)
      cSystem->cpu_write_ram(backing, size, value);
    else
      cSystem->WriteMem(bus, size, value, this);
  }

  // Sequential icache fast path
  // Tracks position within current icache line for back-to-back sequential fetches.
  u32* seq_line_ptr;      // pointer to current icache line data[]
  int   seq_offset;        // next word offset within the line
  int   seq_remaining;     // words left in this line
  u64   seq_next_pc;       // expected PC for sequential hit
  int   seq_cm = -1;       // mode whose access was checked for the sequential span
  int   ins_page_cm = -1;  // mode checked for rem_ins_in_page when icache is disabled

  // Permission checks are independent for each mode (ARM 11.7.2). Keep this
  // derived metadata outside state so the saved-state layout stays unchanged.
  u8    icache_valid_modes[ICACHE_ENTRIES] = {};

  // Data page translation cache: direct-mapped by virtual page (kDpcEntries slots/dir) so a
  // multi-page access pattern doesn't thrash a single slot. The inline load checks one slot.
  // Cached normal accesses use the family-selected mode/ASN; control writes that
  // affect address rules must invalidate it. Privileged VPTE/ALT accesses bypass it.
  static constexpr int kDpcBits    = 7;                  // 128 slots per mode bank (8KB pages -> 1 MB)
  // Page-indexed hint into state.tb[]: FindTBEntry and add_tb probe it before anything else.
  // Entries are validated on use, so a stale hint is harmless and nothing needs clearing.
  // Hashed by page number: Tru64 text (0x120000000) and data (0x140000000) pages share their
  // low page bits, so a low-bits index made each alternation fall through to the linear scan.
  static constexpr int kTbIdxBits = 10;
  static inline u32 tb_idx_slot(u64 virt) { return ((u32)(virt >> 13) * 0x9E3779B1u) >> (32 - kTbIdxBits); }
  u16 m_tb_idx[2][1 << kTbIdxBits] = {};
  inline void tb_index_clear(int t) { memset(m_tb_idx[t], 0, sizeof(m_tb_idx[t])); }
  static constexpr int kDpcEntries = 1 << kDpcBits;
  static constexpr u64 kDpcMask    = (u64) kDpcEntries - 1;
  static inline u64 dpc_index(u64 va) { return (va >> 13) & kDpcMask; }
  struct SDataPageCache {
    u64  virt_page;   // va & ~0x1FFF; write row may include kDpcLLWatchTag
    u64  phys_base;   // pa & ~0x1FFF
    u64  host_bias;   // dram_ptr + phys_base - unmarked VA page; 0 for MMIO (host = bias + va)
    u8   cm;          // selected mode at fill time
    u8   asn;         // selected data ASN at fill time
    bool valid;
  } data_page_cache[2][4 * kDpcEntries];  // [rw][cm bank | dpc_index(va)]; [0]=read, [1]=write
  // Read/write bank offsets, refreshed on native entry and family context writes.
  u32 m_dpc_bank[2] = {};
  // Derived execution context, outside saved state.
  bool m_pal_shadow_enabled = false;
  // Refresh after family control writes.
  inline void sync_register_bank() {
    const auto enabled = m_profile.register_bank.pal_shadow_enabled;
    m_pal_shadow_enabled = enabled && enabled(*this);
  }
  u32 m_jit_mode_bit = 1;
  u32 m_jit_asn = 0;
  u32 m_jit_pal_mode = 3;
  bool m_jit_fp_enabled = false;
  inline void sync_instruction_context() {
    const auto access = m_profile.mmu_address.access(*this, ACCESS_EXEC);
    m_jit_mode_bit = 1u << (access.mode & 3);
    m_jit_asn = (u32)access.asn;
  }
  inline void sync_native_context() {
    sync_register_bank();
    m_jit_pal_mode = pal_access_context().mode;
    m_jit_fp_enabled = fp_enabled();
    for (int rw = 0; rw < 2; ++rw) {
      const auto access = m_profile.mmu_address.access(*this, rw ? ACCESS_WRITE : ACCESS_READ);
      m_dpc_bank[rw] = (u32)(access.mode & 3) * kDpcEntries * (u32)sizeof(SDataPageCache);
    }
    sync_instruction_context();
  }
  inline SDataPageCache& dpc_slot(int rw, u64 va, int mode) { return data_page_cache[rw][((mode & 3) << kDpcBits) | dpc_index(va)]; }
  static_assert(sizeof(SDataPageCache) == 32, "DPC slots stay power-of-two for JIT shift indexing");

  inline void flush_data_page_cache() {
#if defined(JIT_REGPROF) && defined(_WIN32)
    m_dpc_flushes++;
#endif
    // The generated and helper hit paths compare virt_page before using the slot. An all-ones
    // tag cannot equal an 8 KB-aligned virtual page, so a bulk fill invalidates both rows 
    // and avoids excessive stores on native-PAL translation flushes.
    memset(data_page_cache, 0xff, sizeof(data_page_cache));
  }
  inline void invalidate_data_page_cache(u64 virt, u64 match_mask) {
    // If all cache index bits participate in the match, every alias shares one slot per bank.
    if (dpc_index(match_mask) == kDpcMask) {
      const u64 i = dpc_index(virt);
      for (int bank = 0; bank < 4; ++bank) data_page_cache[0][(bank << kDpcBits) | i].virt_page = ~U64(0);
      for (int bank = 0; bank < 4; ++bank) data_page_cache[1][(bank << kDpcBits) | i].virt_page = ~U64(0);
      return;
    }
    // A granularity-hint entry can cover multiple cache indices. 
    for (int rw = 0; rw < 2; ++rw)
      for (int i = 0; i < 4 * kDpcEntries; ++i)
        if (!((data_page_cache[rw][i].virt_page ^ virt) & match_mask))
          data_page_cache[rw][i].virt_page = ~U64(0);
  }

  // ASN switch: bump the chain epoch so compiled chain edges revalidate through the asn-keyed
  // lookup paths (the chain guard checks tag+epoch only). No-op in non-JIT builds.
  void jit_note_asn_change();
  void jit_note_mode_change();

#ifdef ES40_JIT
  // JIT block-discovery engine (per-CPU), allocated in init().
  CJitEngine* m_jit = nullptr;
  s64  m_jit_budget = 0;       // instruction ceiling for a compiled chain
  void* m_link_from = nullptr; // LinkSlot* array the dispatcher should patch
  void* m_jit_helper_tab[20] = {}; // helper fn table
  void* m_jit_exit = nullptr;      // shared epilogue, jumped through by compiled code
#ifdef JIT_STATS
  u64 m_stat_tb[10] = {};          // windowed: dtbm-single, double, itb-miss, dfault, tbia-D, tbiap-D, tbis_d, fills-D, miss w/ hint slot invalid, miss w/ hint slot other page
  u64 m_stat_va[128][2] = {};      // windowed miss-page histogram (page, count)
  u64 m_stat_kick[8] = {};         // windowed: check_int raised by eir / sir / ast / irq_h / timer; delivered; masked-at-poll
#endif
#if defined(JIT_REGPROF) && defined(_WIN32)
  // In-process RIP sampler (ES40_JIT_SAMPLER=1): attributes CPU0's host time to JIT blocks / C++ symbols.
  void*                  m_host_thread = nullptr;
  uint64_t*              m_samples = nullptr;
  std::atomic<uint32_t>  m_nsamples{0};
  std::thread            m_sampler;
  uint64_t               m_dpc_miss[3] = {};   // helper-path page-cache misses: empty / tag conflict / cm-asn
  uint64_t               m_dpc_flushes = 0;
  void jit_sampler_start();
  void jit_sampler_report();
#endif
  void jit_run(int budget);    // drives the ES40_JIT lane via the interpreter
  void jit_flush_blocks();     // invalidate all discovered JIT blocks
  void jit_flush_blocks_asm(); // invalidate only !asm_global blocks (preserve global PAL across ASN flush)
  // Compiled-block memory helpers. descr[7:0] is the transfer size; production
  // memops also put the instruction word in descr[63:32], allowing the helper to deliver
  // an alignment/translation fault once. Return 0 on success, 1 to retry in the interpreter, or 2
  // when the architectural fault was already delivered and state.pc is its PAL entry.
  int jit_unalign(u64 va, u32 ins, int flags, int align);
  static int jit_read(CAlphaCPU* cpu, u64 va, u64 descr, u64* out);
  static int jit_read_phys(CAlphaCPU* cpu, u64 phys, int size_bits, u64* out);  // HW_LD physical: no translation
  static int jit_read_locked(CAlphaCPU* cpu, u64 va, u64 descr, u64* out);  // LDx_L: load + establish LL/SC lock
  static int jit_read_vpte(CAlphaCPU* cpu, u64 va, u64 descr, u64* out);    // HW_LD virtual: translated read / direct native-PAL fault
  static int jit_read_wchk(CAlphaCPU* cpu, u64 va, int size_bits, u64* out);    // HW_LD func 0xa: longword virtual + WrChk
  static int jit_write(CAlphaCPU* cpu, u64 va, u64 descr, u64 value);
  static int jit_unaligned_rw(CAlphaCPU* cpu, u64 va, int size_bits, u32 ins, int rw, u64* data);  // unaligned_fixup: split DRAM access
  static int jit_write_phys(CAlphaCPU* cpu, u64 phys, int size_bits, u64 value);  // HW_ST physical: no translation
  static int jit_fp_read(CAlphaCPU* cpu, u64 va, u32 fa, u64 descr);   // FP format in descr[17:16]
  static int jit_fp_write(CAlphaCPU* cpu, u64 va, u32 fa, u64 descr);
  // STx_C: 0/1 is the store result; 0x100 retries, 0x200 means PAL already selected.
  static u64 jit_stc(CAlphaCPU* cpu, u64 va, u64 descr, u64 value);
  // CALL_PAL OPCDEC trap (privileged func in user mode): GO_PAL(OPCDEC) incl. cpu_clear_lock.
  static void jit_opcdec(CAlphaCPU* cpu, u64 cpc);
  // HW_MFPR (PALmode): return the IPR named in ins; the caller (compiled codegen) writes Ra.
  static u64 jit_hw_mfpr(CAlphaCPU* cpu, u32 ins, bool pal_mode);
  // HW_MTPR (PALmode): dispatch a family-approved compiled write of value (Rb).
  static void jit_hw_mtpr(CAlphaCPU* cpu, u32 instruction, u64 value);
  static void jit_clear_lock(CAlphaCPU* cpu);
  // Indirect jump (JMP/HW_RET): look up the target block; return its chained re-entry or null.
  static void* jit_indirect(CAlphaCPU* cpu, u64 target, void* link_cache);
  static void* jit_indirect_impl(CAlphaCPU* cpu, u64 target, void* link_cache);
  // MISC (0x18) state reads: sel 0=RPCC (cycle counter), 1=RC, 2=RS (read interrupt flag +
  // clear/set). Value the verify can't re-derive -> replayed from the load log like a load.
  static u64 jit_misc(CAlphaCPU* cpu, u32 sel);
  // Int<->FP register moves (ITOFx / FTOIx). fmt: 0=T raw, 1=S, 2=F. Return 1 = FEN-trap bail.
  static int jit_itof(CAlphaCPU* cpu, u32 fc, u64 value, u32 fmt);
  static int jit_ftoi(CAlphaCPU* cpu, u32 fa, u32 fmt, u64* out);
  // FLTL (0x17) non-arithmetic: FPCR moves, CPYSx, FCMOVx, CVTLQ/QL. Return 1 = FEN-trap bail.
  static int jit_fltl(CAlphaCPU* cpu, u32 ins);
  // FLTV (0x15) VAX arith/convert/compare. Return 0 ok / 1 FEN-trap bail / 2 arith trap taken.
  static int jit_fltv(CAlphaCPU* cpu, u32 ins);
  bool m_jit_fltv_trapped = false; // Per-helper trap signal, independent of accumulated EXC_SUM.
  // Verify support: the interpreter pass records each value it loads, and the
  // compiled pass replays them instead of re-reading memory - false mismatch fix
  // must cover a full trace formation, not just a 64-instruction block.
  static constexpr u32 kJitVlogCap = 1024;
  bool m_jit_vreplay = false;  // compiled pass: replay recorded loads, don't re-read
  bool m_jit_vmismatch = false; // any checked output differed in the current replay
#ifdef JIT_VERIFY
  u64 m_verify_issue_base = 0;
  u64 m_verify_cc_control = UINT64_MAX;
  u64 m_verify_tbia[2] = {};
  u64 m_verify_icache_flush[2] = {}; // Full and ASM-selective flushes.
  u32 m_verify_load_state[kJitVlogCap], m_verify_store_state[kJitVlogCap];
#endif
  u32  m_jit_vlog_i  = 0;      // replay cursor
  u32  m_jit_vlog_n  = 0;      // reference loads available to this replay
  bool jit_verify_load_slot(u32& slot);
  u64  m_jit_vlog[kJitVlogCap];   // values the interpreter pass loaded (<= trace span)
  u64  m_jit_vaddr[kJitVlogCap];  // diagnostic: load addresses the interpreter computed
  // Store verify: the interpreter pass records each store (addr,value); the compiled
  // pass compares against it (stores touch memory, not GPRs, so the GPR check can't see them).
  u32  m_jit_slog_i  = 0;      // store-compare cursor
  u32  m_jit_slog_n  = 0;      // reference stores available to this replay
  bool jit_verify_store_slot(u32& slot);
  u64  m_jit_slog_addr[kJitVlogCap];    // store addresses the interpreter pass wrote
  u64  m_jit_slog_val[kJitVlogCap];     // store values the interpreter pass wrote
  u64  m_jit_slog_success[kJitVlogCap]; // STx_C outcome (1/0) the interp pass got; 1 for ordinary stores
#endif

  /// The state structure contains all elements that need to be saved to the statefile
  struct SCPU_state
  {
    u64   pc;             /**< Program counter */
    u64   current_pc;   /**< Virtual address of current instruction */
    u64   pc_phys;
    u64   cc;             /**< IPR CC: Cycle counter [HRM p 5-3] */
    u64   instruction_count;  /**< Number of times doclock has been called */
    bool  cc_ena;         /**< IPR CC_CTL: Cycle counter enabled [HRM p 5-3] */
    std::atomic<bool> check_int;    /**< Interrupt maybe pending; raised cross-thread by irq_h() */
    std::atomic<bool> check_timers; /**< Delayed-irq countdown pending; set cross-thread by irq_h() */
    bool  fpen;           /**< IPR PCTX: fpe (floating point enable) [HRM p 5-21..23] */
    int   cm;           /**< IPR IER_CM: cm (current mode) [HRM p 5-9..10] */
    int   asn0;         /**< IPR DTB_ASN0: data ASN [HRM p 5-28] */
    int   asn;          /**< IPR PCTX: asn (address space number) [HRM p 5-21..22] */
    u64   exc_addr;     /**< IPR EXC_ADDR: address of last exception [HRM p 5-8] */

    u64   r[64];          /**< Integer registers (0-31 GPRs, 32-63 EV68 shadows or EV4 PAL_TEMP) */

    u64   f[64];    /**< Floating point registers (0-31 normal, 32-63 shadow) */

    bool  wait_for_start;
    u8    ev4_sl_xmit;    // SL_XMIT.TMT drives sRomClk_h after SROM load (21064 HRM 5.2.20).
    u64   pal_base;       /**< IPR PAL_BASE [HRM: p 5-15] */
    u64   dc_stat;        /**< IPR DC_STAT: Dcache status [HRM p 5-31..32] */
    bool  ppcen;          /**< IPR PCTX: ppce (proc perf counting enable) [HRM p 5-21..23] */
    u64   i_stat;         /**< IPR I_STAT: Ibox status [HRM p 5-18..20] */
    u64   pctr_ctl;       /**< IPR PCTR_CTL [HRM p 5-23..25] */
    u32   cc_offset;      /**< IPR CC: Cycle counter offset [HRM p 5-3] */
    u64   dc_ctl;         /**< IPR DC_CTL: Dcache control [HRM p 5-30..31] */
    int   alt_cm;         /**< IPR DTB_ALTMODE: alternative cm for HW_LD/HW_ST [HRM p 5-26..27] */
    int   smc;            /**< IPR M_CTL: smc (speculative miss control) [HRM p 5-29..30] */
    bool  sde;            /**< IPR I_CTL: sde[1] (PALshadow enable) [HRM p 5-15..18] */
    u8    ev4_va_locked;  // VA and MM_CSR share a lock (21064 HRM 5.3.5). Uses saved-state padding.
    u8    ev4_dc_stat_unlocked; // Model the potentially locked reset state as locked (21064-AA data sheet, Table 3-8).
    bool  ev4_swc_blocked;  // Non-/S floating trap observed since the last EXC_SUM write.
    u64   fault_va;       /**< IPR VA: virtual address of last Dstream miss or fault [HRM p 5-4] */
    u64   va_form_va;     /**< EV68 VA_FORM source or EV4 EXC_SUM serial register mask (21064 HRM 5.2.12). */
    u64   exc_sum;        /**< IPR EXC_SUM: exception summary [HRM p 5-13..15] */
    int   i_ctl_va_mode;  /**< IPR I_CTL: (va_form_32 + va_48) [HRM p 5-15..17] */
    int   va_ctl_va_mode; /**< IPR VA_CTL: (va_form_32 + va_48) [HRM p 5-4] */
    u64   i_ctl_vptb;     /**< IPR I_CTL: vptb (virtual page table base) [HRM p 5-15..16] */
    u64   va_ctl_vptb;    /**< IPR VA_CTL: vptb (virtual page table base) [HRM p 5-4] */
    int   asn1;         /**< IPR DTB_ASN1: asn (address space number) [HRM p 5-28] */
    int   eien;         /**< IPR IER_CM: eien (external interrupt enable) [HRM p 5-9..10] */
    int   slen;         /**< IPR IER_CM: slen (serial line interrupt enable) [HRM p 5-9..10] */
    int   cren;         /**< IPR IER_CM: cren (corrected read error int enable) [HRM p 5-9..10] */
    int   pcen;         /**< IPR IER_CM: pcen (perf counter interrupt enable) [HRM p 5-9..10] */
    int   sien;         /**< IPR IER_CM: sien (software interrupt enable) [HRM p 5-9..10] */
    int   asten;        /**< IPR IER_CM: asten (AST interrupt enable) [HRM p 5-9..10] */
    int   sir;          /**< IPR SIRR: sir (software interrupt request) [HRM p 5-10..11] */
    std::atomic<int> eir;  /**< external interrupt request; raised cross-thread by irq_h() */
    int   slr;          /**< serial line interrupt request */
    int   crr;          /**< corrected read error interrupt */
    int   pcr;          /**< perf counter interrupt */
    int   astrr;        /**< IPR PCTX: astrr (AST request) [HRM p 5-21..22] */
    int   aster;        /**< IPR PCTX: aster (AST enable) [HRM p 5-21..22] */
    u64   ibox_ctl;     /**< EV4 ICCSR read image or remaining EV68 I_CTL fields. */
    u64   mm_stat;      /**< Memory fault status: EV68 MM_STAT or EV4 MM_CSR. */
    bool  hwe;          /**< IPR I_CLT: hwe (allow palmode ins in kernel mode) [HRM p 5-15..17] */
    u8    ev4_tb_gh;    // TB_CTL granularity hint (21064 HRM 5.3.1).
    u8    ev4_itb_next[2]; // Independent small- and large-page pointers (21064 HRM 5.2.2).
    int   m_ctl_spe;    /**< IPR M_CTL: spe (Super Page mode enabled) [HRM p 5-29..30] */
    int   i_ctl_spe;    /**< IPR I_CTL: spe (Super Page mode enabled) [HRM p 5-15..18] */
    union {
      u64 pmpc;
      u64 ev4_itb_pte_temp; // ITB readback latch (21064 HRM 5.2.4).
    };
    u64   ev4_dtb_pte_temp; // DTB readback latch (21064 HRM 5.3.3).
    u64   fpcr;         /**< Floating-Point Control Register [HRM p 2-36] */
    bool  bIntrFlag;

    /**
     * \brief Instruction cache entry.
     *
     * An instruction cache entry contains the address and address space number
     * (ASN) + 16 32-bit instructions. [HRM 2-11]
     **/
    struct SICache
    {
      int   asn;        /**< Address Space Number */
      u32   data[ICACHE_LINE_SIZE]; /**< Actual cached instructions  */
      u64   address;          /**< Address of first instruction */
      u64   p_address;        /**< Physical address of first instruction */
      bool  asm_bit;          /**< Address Space Match bit */
      bool  valid;            /**< Valid cache entry */
    } icache[ICACHE_ENTRIES]; /**< Instruction cache entries [HRM p 2-11] */
    int next_icache;          /**< Number of next cache entry to use */
    int last_found_icache;    /**< Number of last cache entry found */

    /**
     * \brief Translation Buffer Entry.
     *
     * A translation buffer entry provides the mapping from a page of virtual memory to a page of physical memory.
     **/
    struct STBEntry
    {
      u64   virt;         /**< Virtual address of page*/
      u64   phys;         /**< Physical address of page*/
      u64   match_mask;   /**< The virtual address has to match for these bits to be a hit*/
      u64   keep_mask;    /**< This part of the virtual address is OR-ed with the phys address*/
      int   asn;          /**< Address Space Number*/
      int   asm_bit;      /**< Address Space Match bit*/
      int   access[2][4]; /**< Access permitted [read/write][current mode]*/
      int   fault[3];     /**< Fault on access [read/write/execute]*/
      bool  valid;        /**< Valid entry*/
      u64 translated_address(u64 address) const { return (phys & ~keep_mask) | (address & keep_mask); }
    } tb[2][TB_ENTRIES];  /**< Unified Dstream TB model plus Istream TB entries */

    int   next_tb[2];     /**< Number of next translation buffer entry to use */
    int   last_found_tb[2][2];  /**< Number of last translation buffer entry found */
    u32   rem_ins_in_page;      /**< Number of instructions remaining in current page */
    int   iProcNum; /**< number of the current processor (0 in a 1-processor system) */
    u64   last_tb_virt;       /**< EV68 ITB_TAG or EV4 TB_TAG for the next PTE write. */
    bool  pal_vms;            /**< Family-selected VMS PAL replacements enabled. */
    int   irq_h_timer[6];     /**< Delayed IRQ_H[0:5] timers; guarded by m_irq_lock while running */
  } state;  /**< Determines CPU state that needs to be saved to the state file */

  Ev4ArithmeticTrapView ev4_arithmetic_state()
  {
    return {state.exc_sum, state.va_form_va, state.ev4_swc_blocked};
  }

  // An unstalled EV4 read on the next issue sees the pre-write value (HRM 4.6).
  struct {
    u64 next_issue, next_pc, slot, old_value;
  } m_pal_temp_write{};

  // Serialize timer expiry and line cancellation as one transition. Keep this
  // outside (and after) state to preserve its saved layout and JIT offsets.
  // Lock order: device bus -> drir_lock -> m_irq_lock; no device callbacks here.
  std::mutex m_irq_lock;

  u64 last_dtb_virt[2];   /**< DTB_TAG0/1 staging registers for DTB_PTE0/1 writes */

#ifdef IDB
  u64 current_pc_physical;  /**< Physical address of current instruction */
  u32 last_instruction;
  u64 last_read_loc;
  u64 last_write_loc;
#endif
};

/** Translate raw register (0..31) number to a number that takes PALshadow
    registers into consideration (0..63). Considers the program counter
    (to determine if we're in PALmode), and the model-selected shadow enable. */
#define RREG(a) m_profile.register_bank.slot((a), (state.pc & 1) && m_pal_shadow_enabled)

    /**
     * Empty the instruction cache.
     **/
inline void CAlphaCPU::flush_icache()
{
  if (m_profile.instruction_fetch.invalidate)
    m_profile.instruction_fetch.invalidate(*this, false);
#ifdef ES40_JIT
  jit_flush_blocks();
#endif
}

/**
 * Empty the instruction cache of lines with the ASM bit clear.
 **/
inline void CAlphaCPU::flush_icache_asm()
{
  if (m_profile.instruction_fetch.invalidate)
    m_profile.instruction_fetch.invalidate(*this, true);
#ifdef ES40_JIT
  jit_flush_blocks_asm();   // preserve global (ASM-bit) JIT blocks, matching the icache ASM-bit rule
#endif
}

/**
 * Set the PALcode BASE register and apply family compatibility handling.
 **/
inline void CAlphaCPU::set_PAL_BASE(u64 pb)
{
  const u64 old_base = state.pal_base;
  const bool old_hle = state.pal_vms;
  state.pal_base = pb;
  state.pal_vms = false;
  if (m_profile.pal.base_changed)
    m_profile.pal.base_changed(*this, old_base, old_hle);
}

inline bool CAlphaCPU::fp_enabled() const
{
  const auto enabled = m_profile.fp_start.enabled;
  return enabled && enabled(*this);
}

inline bool CAlphaCPU::fp_start()
{
  if (!fp_enabled()) return false;
  if (m_profile.fp_start.clear_exception_summary) state.exc_sum = 0;
  return true;
}

inline void CAlphaCPU::instruction_fetch_event(AlphaInstructionFetchEvent event)
{
  if (m_profile.instruction_fetch.lifecycle)
    m_profile.instruction_fetch.lifecycle(*this, event);
}

inline int CAlphaCPU::fetch_instruction(u32* instruction)
{
  return m_profile.instruction_fetch.fetch
    ? m_profile.instruction_fetch.fetch(*this, instruction) : 1;
}

inline AlphaInstructionMapping CAlphaCPU::probe_instruction_source(u64 pc)
{
  return m_profile.instruction_fetch.probe
    ? m_profile.instruction_fetch.probe(*this, pc) : AlphaInstructionMapping{};
}

inline bool CAlphaCPU::peek_cached_instruction(u32* instruction) const
{
  return m_profile.instruction_fetch.peek_cached
    && m_profile.instruction_fetch.peek_cached(*this, instruction);
}

inline bool CAlphaCPU::instruction_source_matches(u64 start_pc, u32 count) const
{
  return m_profile.instruction_fetch.matches_interpreted
    && m_profile.instruction_fetch.matches_interpreted(*this, start_pc, count);
}

inline bool CAlphaCPU::instruction_source_can_chain(u64 target) const
{
  return m_profile.instruction_fetch.can_chain
    && m_profile.instruction_fetch.can_chain(*this, target);
}

inline AlphaInstructionSource CAlphaCPU::instruction_sources()
{
  return {this, [](void* context, std::uint64_t pc) -> AlphaInstructionSourceView {
    auto& cpu = *static_cast<CAlphaCPU*>(context);
    return cpu.m_profile.instruction_fetch.source
      ? cpu.m_profile.instruction_fetch.source(cpu, pc) : AlphaInstructionSourceView{};
  }};
}


/**
 * Return processor number.
 **/
inline int CAlphaCPU::get_cpuid()
{
  return state.iProcNum;
}

// CPU-local mode.
inline void CAlphaCPU::kick_int_if_pending()
{
  if (m_profile.interrupt.pending && m_profile.interrupt.pending(*this))
    state.check_int = true;
}

/**
 * Assert or release an external interrupt line to the cpu.
 **/
inline void CAlphaCPU::irq_h(int number, bool assert, int delay)
{
  std::unique_lock<std::mutex> irq_lock(m_irq_lock);
  const int bit = 1 << number;
  bool  active = (state.eir & bit) || state.irq_h_timer[number];
  if (assert && !active)
  {
    if (delay)
    {
      state.irq_h_timer[number] = delay;
      state.check_timers = true;
    }
    else
    {
      state.eir |= bit;
#ifdef JIT_STATS
      m_stat_kick[3]++;
#endif
      state.check_int = true;
    }

    irq_lock.unlock();
    wake_idle();
    return;
  }

  if (assert && (state.eir & bit))
  {
    // New request on an already-high line - a second device asserting while
    // the first is still being serviced. 
    // The level in eir is already correct, but check_int was consumed when the 
    // interrupt was dispatched, and after its REI nothing re-polls.
    // Re-kick so it is picked up at the next dispatch boundary, matching real hardware.
    state.check_int = true;
    irq_lock.unlock();
    wake_idle();
    return;
  }

  if (!assert && active)
  {
    state.eir &= ~bit;
    state.irq_h_timer[number] = 0;
    bool timers_pending = false;
    for (int i = 0; i < 6; i++)
    {
      if (state.irq_h_timer[i])
        timers_pending = true;
    }
    state.check_timers = timers_pending;
  }
}

/**
 * Return program counter value.
 **/
inline u64 CAlphaCPU::get_pc()
{
  return state.pc;
}

#ifdef IDB

/**
 * Return the physical address the program counter refers to.
 **/
inline u64 CAlphaCPU::get_current_pc_physical()
{
  return state.pc_phys;
}
#endif

/**
 * Return program counter value without PALmode bit.
 **/
inline u64 CAlphaCPU::get_clean_pc()
{
  return state.pc & ~U64(0x3);
}

/**
 * Jump to next instruction
 **/
inline void CAlphaCPU::next_pc()
{
  state.pc += 4;
  instruction_fetch_event(AlphaInstructionFetchEvent::AdvancePC);
}

/**
 * Set program counter to a certain value.
 **/
inline void CAlphaCPU::set_pc(u64 p_pc)
{
  state.pc = p_pc;
  instruction_fetch_event(AlphaInstructionFetchEvent::RedirectPC);
}

/**
 * Add  value to the program counter.
 **/
inline void CAlphaCPU::add_pc(u64 a_pc)
{
  state.pc += a_pc;
  instruction_fetch_event(AlphaInstructionFetchEvent::RedirectPC);
}

/**
 * Get a register value.
 * If \a translate is true, use shadow registers if currently enabled.
 **/
inline u64 CAlphaCPU::get_r(int i, bool translate)
{
  if (translate)
    return state.r[RREG(i)];
  else
    return state.r[i];
}

/**
 * Get a fp register value.
 **/
inline u64 CAlphaCPU::get_f(int i)
{
  return state.f[i];
}

/**
 * Set a register value
 **/
inline void CAlphaCPU::set_r(int reg, u64 value)
{
  state.r[reg] = value;
}

/**
 * Set a fp register value
 **/
inline void CAlphaCPU::set_f(int reg, u64 value)
{
  state.f[reg] = value;
}

/**
 * Get the PALcode base register.
 **/
inline u64 CAlphaCPU::get_pal_base()
{
  return state.pal_base;
}

/**
 * Get the processor base register.
 * A bit fuzzy...
 **/
inline u64 CAlphaCPU::get_prbr(void)
{
  const auto read = m_profile.pal.trace_prbr;
  return read ? read(*this) : 0;
}

/**
 * Get the hardware process control block address.
 **/
inline u64 CAlphaCPU::get_hwpcb(void)
{
  const auto read = m_profile.pal.trace_hwpcb;
  return read ? read(*this) : 0;
}

#if defined(IDB)
/**
 * Return the last instruction executed.
 **/
inline u32 CAlphaCPU::get_last_instruction(void)
{
  return last_instruction;
}
#endif
extern bool bTB_Debug;
#endif // !defined(INCLUDED_ALPHACPU_H)
