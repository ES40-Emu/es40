/* ES40 Emulator.
 * Copyright (C) 2007-2008 by the ES40 Emulator Project
 * Copyright (C) 2023-2026 by gdwnldsKSC
 * Copyright (C) 2026 by Scott Klein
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

 //#define CONSTANT_TIME_FACTOR 100

 /**
  * \file
  * Contains the code for the emulated DecChip 21264CB EV68 Alpha processor.
  *
  * $Id$
  *
  * X-1.82       Camiel Vanderhoeven                             15-MAR-2008
  *   a) Added CONSTANT_TIME_FACTOR define to lock the CPU timing.
  *   b) Fixed a bug in SPE0 handling, spotted by David Hittner.
  *
  * X-1.81       Camiel Vanderhoeven                             12-JUN-2008
  *   a) Support to keep secondary CPUs waiting until activated from primary.
  *   b) New unaligned memory access handling.
  *   c) Fixed support for current_pc_physical handling with new icache.
  *
  * X-1.80       Camiel Vanderhoeven                             31-MAY-2008
  *      Changes to include parts of Poco.
  *
  * X-1.79       Camiel Vanderhoeven                             26-MAR-2008
  *      Fix compiler warnings.
  *
  * X-1.78       Camiel Vanderhoeven                             19-MAR-2008
  *      IDB versions compileable again.
  *
  * X-1.77       Camiel Vanderhoeven                             15-MAR-2008
  *      Remove confusing outer for-loop in CAlphaCPU::run().
  *
  * X-1.76       Camiel Vanderhoeven                             14-MAR-2008
  *      Formatting.
  *
  * X-1.75       Camiel Vanderhoeven                             14-MAR-2008
  *   1. More meaningful exceptions replace throwing (int) 1.
  *   2. U64 macro replaces X64 macro.
  *
  * X-1.74       Camiel Vanderhoeven                             13-MAR-2008
  *      Create init(), start_threads() and stop_threads() functions.
  *
  * X-1.73       Camiel Vanderhoeven                             11-MAR-2008
  *      Don't printf calibration loop.
  *
  * X-1.72       Camiel Vanderhoeven                             05-MAR-2008
  *      Multi-threading version.
  *
  * X-1.71       Camiel Vanderhoeven                             04-MAR-2008
  *      Support some basic MP features. (CPUID read from C-Chip MISC
  *      register, inter-processor interrupts)
  *
  * X-1.70       Camiel Vanderhoeven                             29-FEB-2008
  *      Comments.
  *
  * X-1.69       Brian Wheeler                                   29-FEB-2008
  *      Add BREAKPOINT INSTRUCTION command to IDB.
  *
  * X-1.68       Brian Wheeler                                   27-FEB-2008
  *      Avoid compiler warnings.
  *
  * X-1.67       Camiel Vanderhoeven                             08-FEB-2008
  *      Show originating device name on memory errors.
  *
  * X-1.66       Camiel Vanderhoeven                             05-FEB-2008
  *      Only use new floating-point code when HAVE_NEW_FP has been defined.
  *
  * X-1.65       Camiel Vanderhoeven                             01-FEB-2008
  *      Avoid unnecessary shift-operations to calculate constant values.
  *
  * X-1.64       Camiel Vanderhoeven                             30-JAN-2008
  *      Always use set_pc or add_pc to change the program counter.
  *
  * X-1.63       Camiel Vanderhoeven                             30-JAN-2008
  *      Remember number of instructions left in current memory page, so
  *      that the translation-buffer doens't need to be consulted on every
  *      instruction fetch when the Icache is disabled.
  *
  * X-1.62       Camiel Vanderhoeven                             29-JAN-2008
  *      Comments.
  *
  * X-1.61       Camiel Vanderhoeven                             29-JAN-2008
  *      Undid last change, remember separate last found translation-buffer
  *      entries for read and wrote operations. This should help with memory
  *      copy operations.
  *
  * X-1.60       Camiel Vanderhoeven                             27-JAN-2008
  *      Have GO_PAL throw an exception, so we don't continue doing what we
  *      were doing before the exception was taken.
  *
  * X-1.59       Camiel Vanderhoeven                             26-JAN-2008
  *      Made IDB compile again.
  *
  * X-1.58       Camiel Vanderhoeven                             25-JAN-2008
  *      Added option to disable the icache.
  *
  * X-1.57       Camiel Vanderhoeven                             22-JAN-2008
  *      Nicer initialization of "state" structure.
  *
  * X-1.56       Camiel Vanderhoeven                             22-JAN-2008
  *      Implemented missing /V integer instructions.
  *
  * X-1.55       Camiel Vanderhoeven                             21-JAN-2008
  *      Moved some macro's to cpu_defs.h; implement new floating-point code.
  *
  * X-1.54       Camiel Vanderhoeven                             19-JAN-2008
  *      Run CPU in a separate thread if CPU_THREADS is defined.
  *      NOTA BENE: This is very experimental, and has several problems.
  *
  * X-1.53       Camiel Vanderhoeven                             18-JAN-2008
  *      Replaced sext_64 inlines with sext_u64_<bits> inlines for
  *      performance reasons (thanks to David Hittner for spotting this!);
  *      Process device interrupts after a 100-cpu-cycle delay.
  *
  * X-1.52       David Hittner                                   16-JAN-2008
  *      Added ADDL/V instruction, added MIPS estimate (define MIPS_ESTIMATE)
  *
  * X-1.51       Camiel Vanderhoeven                             08-JAN-2008
  *      Removed last references to IDE disk read SRM replacement.
  *
  * X-1.50       Camiel Vanderhoeven                             30-DEC-2007
  *      Print file id on initialization.
  *
  * X-1.49       Camiel Vanderhoeven                             28-DEC-2007
  *      Keep the compiler happy.
  *
  * X-1.48       Camiel Vanderhoeven                             17-DEC-2007
  *      SaveState file format 2.1
  *
  * X-1.47       Camiel Vanderhoeven                             10-DEC-2007
  *      Use configurator.
  *
  * X-1.46       Camiel Vanderhoeven                             2-DEC-2007
  *      Changed the way translation buffers work, the way interrupts work.
  *
  * X-1.45       Brian Wheeler                                   1-DEC-2007
  *      Added support for instruction counting, underlined lines in
  *      listings, corrected some unsigned/signed issues.
  *
  * X-1.44       Camiel Vanderhoeven                             16-NOV-2007
  *      Avoid more compiler warnings.
  *
  * X-1.43       Camiel Vanderhoeven                             16-NOV-2007
  *      Avoid compiler warning about default without any cases.
  *
  * X-1.42       Camiel Vanderhoeven                             08-NOV-2007
  *      Instruction set complete now.
  *
  * X-1.41       Camiel Vanderhoeven                             06-NOV-2007
  *      Performance improvements to ICACHE: last result is kept; cache
  *      lines are larger (512 DWORDS in stead of 16 DWORDS), cache size is
  *      configurable (both number of cache lines and size of each cache
  *      line), memcpy is used to move memory into the ICACHE.
  *      CAVEAT: ICACHE can only be filled from memory (not from I/O).
  *
  * X-1.40       Camiel Vanderhoeven                             02-NOV-2007
  *      Added integer /V instructions.
  *
  * X-1.39       Camiel Vanderhoeven                             02-NOV-2007
  *      Added missing floating point instructions.
  *
  * X-1.38       Eduardo Marcelo Ferrat                          31-OCT-2007
  *      EXC_SUM contained the wrong register (3 in stead of 1) on a DTBM
  *      exception. Added instructions for CVTDG, CVTGD, MULG, CVTGF.
  *
  * X-1.37       Camiel Vanderhoeven                             18-APR-2007
  *      Faster lockstep mechanism (send info 50 cpu cycles at a time)
  *
  * X-1.36       Camiel Vanderhoeven                             11-APR-2007
  *      Moved all data that should be saved to a state file to a structure
  *      "state".
  *
  * X-1.35	Camiel Vanderhoeven				10-APR-2007
  *	New mechanism for SRM replacements. Where these need to be executed,
  *	CSystem::LoadROM() puts a special opcode (a CALL_PAL instruction
  *	with an otherwise illegal operand of 0x01234xx) in memory.
  *	CAlphaCPU::DoClock() recognizes these opcodes and performs the SRM
  *	action.
  *
  * X-1.34	Camiel Vanderhoeven				10-APR-2007
  *	Unintentional version number increase.
  *
  * X-1.33       Camiel Vanderhoeven                             30-MAR-2007
  *      Formatting.
  *
  * X-1.32	Camiel Vanderhoeven				29-MAR-2007
  *	Added AST to the list of conditions that cause the processor to go to
  *	the interrupt PAL vector (680).
  *
  * X-1.31	Brian Wheeler					28-MAR-2007
  *	Fixed missing ) after #if !defined(SRM_NO_SPEEDUPS
  *
  * X-1.30	Camiel Vanderhoeven				26-MAR-2007
  *   a)	Possibility to disable SRM-code replacements with the defines
  *	SRM_NO_IDE, SRM_NO_SRL, and SRM_NO_SPEEDUPS
  *   b) Possibility to send SRM-code replacement debugging messages to the
  *	console, with the defines DEBUG_SRM_IDE and DEBUG_SRM_SRL
  *   c)	Added software-interrupts to the list of conditions that can cause
  *	the processot to go to the interrupt PAL vector (680)
  *
  * X-1.29	Camiel Vanderhoeven				14-MAR-2007
  *	Formatting.
  *
  * X-1.28	Camiel Vanderhoeven				14-MAR-2007
  *	Fixed typo in "case 0x22: OP(CPYSE,F12_f3);"
  *
  * X-1.27	Camiel Vanderhoeven				13-MAR-2007
  *	Added some floating-point opcodes, added es_float.h inclusion
  *
  * X-1.26	Camiel Vanderhoeven				12-MAR-2007
  *   a)	Changed call to CTranslationBuffer::convert_address (arguments list
  *	changed)
  *   b) Set values for EXC_SUM and MM_STAT on various exceptions
  *
  * X-1.25	Camiel Vanderhoeven				9-MAR-2007
  *	In the listing-process, addresses were executed twice
  *
  * X-1.24	Camiel Vanderhoeven				8-MAR-2007
  *   a)	Changed call to CTranslationBuffer::write_pte (arguments list
  *	changed)
  *   b)	Backed-out X-1.23 as real problem was solved. (X-1.3 in cpu_bwx.h)
  *
  * X-1.23	Camiel Vanderhoeven				7-MAR-2007
  *	HACK to stop APB.EXE from crashing when passing bootflags
  *
  * X-1.22	Camiel Vanderhoeven				3-MAR-2007
  *	Wrote code to be executed in stead of SRM console code for writing
  *	to the serial port, and reading from IDE disks. Mechanism is based
  *	on recognition of the PC value. Should be replaced with a better
  *	mechanism in the future.
  *
  * X-1.21	Camiel Vanderhoeven				2-MAR-2007
  *	Initialize debug_string to "".
  *
  * X-1.20	Camiel Vanderhoeven				2-MAR-2007
  *	Fixed problem in Save and RestoreState; argument f conflicted with
  *	class member f.
  *
  * X-1.19	Camiel Vanderhoeven				28-FEB-2007
  *	Added support for the lockstep-mechanism.
  *
  * X-1.18	Camiel Vanderhoeven				27-FEB-2007
  *	Removed an unreachable "return 0;" line from DoClock
  *
  * X-1.17	Camiel Vanderhoeven				22-FEB-2007
  *	E_FAULT returned from translation buffer now causes DFAULT exception
  *
  * X-1.16	Camiel Vanderhoven				22-FEB-2007
  *   a)	Changed call to CTranslationBuffer::convert_address (arguments list
  *	changed)
  *   b)	Fixed HW_MTPR and HW_MFPR opcodes
  *
  * X-1.15	Camiel Vanderhoeven				19-FEB-2007
  *	Fixed preprocessor macro concatenation bug (used ## both before and
  *	after the literal; changed this to only before).
  *
  * X-1.14	Camiel Vanderhoeven				18-FEB-2007
  *	Put all actual code behind the processor opcodes in cpu_xxx.h include
  *	files, and replaced them with OP(...,...) macro's in this file.
  *
  * X-1.13       Camiel Vanderhoeven                             16-FEB-2007
  *   a) Added CAlphaCPU::listing.
  *   b) Clocking changes (due to changes in CSystem): CAlphaCPU::DoClock now
  *      returns a value, and the CPU is registered as a fast clocked device.
  *
  * X-1.12       Brian Wheeler                                   13-FEB-2007
  *      Different algorithm used for UMULH (previous algorithm suffered from
  *      portability issues).
  *
  * X-1.11       Camiel Vanderhoeven                             13-FEB-2007
  *   a) Bugfix in the UMULH instruction.
  *   b) Bugfix in the HW_MTPR VA_CTL instruction. Now updates va_ctl_va_mode
  *      instead of i_ctl_va_mode.
  *
  * X-1.10       Camiel Vanderhoeven                             12-FEB-2007
  *   a) Moved debugging macro's to cpu_debug.h
  *   b) Cleaned up SEXT and REG macro's (a lot neater now)
  *   c) Moved CAlphaCPU::get_r and CAlphaCPU::get_prbr to AlphaCPU.h as
  *      inline functions
  *   d) Use SEXT macro in a some places where exotic constructions were used
  *      previously
  *
  * X-1.9        Camiel Vanderhoeven                             12-FEB-2007
  *   a) Added X64_BYTE, X64_WORD, X64_LONG and X64_QUAD, and used these
  *      instead of the corresponding values.
  *   b) Added ier to the variables that are saved to the state file.
  *
  * X-1.8        Camiel Vanderhoeven                             9-FEB-2007
  *   a) Moved debugging flags (booleans) to CSystem.cpp.
  *   b) Removed loggin of last_write_loc and last_write_val
  *
  * X-1.7        Camiel Vanderhoeven                             7-FEB-2007
  *      Made various dubugging-related statements dependent on the
  *      definition of IDB (interactive debugger)
  *
  * X-1.6        Camiel Vanderhoeven                             3-FEB-2007
  *      Inline function printable moved to StdAfx.h
  *
  * X-1.5        Brian Wheeler                                   3-FEB-2007
  *      Formatting.
  *
  * X-1.4        Brian Wheeler                                   3-FEB-2007
  *      More scanf and printf statements made compatible with Linux/GCC/glibc.
  *
  * X-1.3        Brian Wheeler                                   3-FEB-2007
  *      Scanf and printf statements made compatible with Linux/GCC/glibc.
  *
  * X-1.2        Brian Wheeler                                   3-FEB-2007
  *      Includes are now case-correct (necessary on Linux)
  *
  * X-1.1        Camiel Vanderhoeven                             19-JAN-2007
  *      Initial version in CVS.
  **/
#include "StdAfx.h"
#include "AlphaCPU.h"
#include "EV4/Ev4IPR.h"
#include "jit/jitengine.h"
#include "TraceEngine.h"
#include "network/lockstep.h"
#include "cpu_memory.h"
#include "cpu_control.h"
#include "cpu_arith.h"
#include "cpu_logical.h"
#include "cpu_bwx.h"
#include "cpu_fp_memory.h"
#include "cpu_fp_branch.h"
#include "cpu_fp_operate.h"
#include "cpu_misc.h"
#include "cpu_vax.h"
#include "cpu_mvi.h"
#include "cpu_pal.h"
#include "cpu_debug.h"
#include "diag_rpcc.h"
#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>   // _mm_setcsr: pin host MXCSR for the JIT SSE FP path
#elif defined(_M_ARM64)
#include <intrin.h>       // _WriteStatusReg: pin host FPCR for the JIT A64 FP path
#endif
#include <thread>        // std::this_thread::sleep_for (idle_nap)
#include <vector>

void CAlphaCPU::release_threads()
{
	try {
		mySemaphore.set();
	}
	catch (const std::overflow_error&) {
		// Already signaled, nothing to do
	}
}

void CAlphaCPU::run()
{
	try
	{
		mySemaphore.wait();
		while (state.wait_for_start)
		{
			if (StopThread)
				return;
			CThread::sleep(1);
		}
		printf("*** CPU%d *** STARTING ***\n", get_cpuid());
#if defined(ES40_JIT_X64)
		// Code can survive LoadROM and an earlier worker thread.
		if (m_jit) CJitEngine::serialize_code();
#endif
#if defined(JIT_REGPROF) && defined(_WIN32)
		if (m_jit && get_cpuid() == 0 && getenv("ES40_JIT_SAMPLER")) jit_sampler_start();
#endif

#if defined(_M_X64) || defined(__x86_64__)
		// Pin host SSE state for the JIT FP path: round-nearest, exceptions masked,
		// FTZ/DAZ off (denormal results must materialize to hit the interp-bail).
		_mm_setcsr(0x1F80);
#elif defined(_M_ARM64)
		// Same pin for the A64 JIT FP path: FPCR = 0 is RN, FZ/FZ16 off, DN off, traps masked.
		_WriteStatusReg(ARM64_FPCR, 0);
#elif defined(__aarch64__)
		// Same pin for the A64 JIT FP path: FPCR = 0 is RN, FZ/FZ16 off, DN off, traps masked.
		{ const unsigned long long fpcr_default = 0; __asm__ __volatile__("msr fpcr, %0" :: "r"(fpcr_default)); }
#endif

		// Re-base the timing-calibration epoch to when execution actually begins:
		// a secondary parks (wait_for_start) before the primary releases it, so
		// leaving start_time at init time makes check_state() derive a wildly
		// wrong cc_per_instruction (huge elapsed wall-time vs ~0 instructions).
		start_time = std::chrono::steady_clock::now();
		next_timer_fire = start_time;
		tick_last_fire = start_time;
		cc_last_sync = start_time;
		cc_large = 0;
		if (m_pal_temp_write.next_issue == state.instruction_count + 1)
			m_pal_temp_write.next_issue = 1;
		else
			m_pal_temp_write = {};
		state.instruction_count = 0;
		reset_idle_detector();
		prev_icount = 0;
		prev_cc = 0;
		prev_time = 0;

		for (;;)
		{
			if (StopThread)
				return;
#ifdef ES40_JIT
			// One chain ceiling per batch of clock and timer work.
			jit_run((int) CJitEngine::kChainCeiling);
#else
			// execute() now owns a 512-instruction batch. Calling it 2,000 times
			// here accidentally turned one scheduler turn into ~1M instructions,
			// starving peer CPUs and device workers during native-PAL SMP handoffs.
			execute();
			CThread::yield();
#endif
			if (cSystem && cSystem->IsSystemResetRequested())
			{
				CThread::sleep(1);
				continue;
			}
		}
	}
	catch (CException& e)
	{
		printf("Exception in CPU thread: %s.\n", e.displayText().c_str());

		// Let the thread die...
	}
}

// Discard evidence from the previous execution history without changing guest state.
void CAlphaCPU::reset_idle_detector()
{
	idle_spin_min_instr = 0;   // Relearn from the next dispatch's instruction budget.
	m_spin_ic = state.instruction_count;
	m_spin_hits = 0;
	for (auto& pc : m_spin_set)
		pc = 0;
	for (auto& v : m_spin_loop)
		v = IDLE_LOOP_UNKNOWN;
	m_spin_set_n = 0;
	if (m_idle_armed && cSystem)
		cSystem->idle_watch_disarm(state.iProcNum);
	m_idle_armed = false;
	m_spin_engaged_n = 0;
	m_spin_rejected_n = 0;
	m_spin_traced_n = 0;
	m_ipl0_ier_known = false;
}

// Read the idle_detect settings; shared by init and system reset.
void CAlphaCPU::load_idle_config()
{
	const char* _m = myCfg->get_text_value("idle_detect", "off");
	idle_rule = idle_method_by_name(_m);
	if (idle_rule < 0)
	{
		printf("*** CPU%d *** unknown idle_detect \"%s\" -- idle detection OFF. Known:", get_cpuid(), _m);
		for (int _i = 0; idle_methods[_i].name; _i++)
			printf(" %s", idle_methods[_i].name);
		printf("\n");
		idle_rule = RULE_NONE;
	}
	idle_spin_count = (u32) myCfg->get_num_value("idle_spin_count", false, 2);
	idle_nap_poll_us = (u32) myCfg->get_num_value("idle_nap_poll_us", false, 100);
	idle_mp_nap_us = (u32) myCfg->get_num_value("idle_mp_nap_us", false, 0);
	idle_mp_wake = myCfg->get_bool_value("idle_mp_wake", false);
	idle_detect_debug = myCfg->get_bool_value("idle_detect_debug", false);
	if (idle_nap_poll_us < 1)
		idle_nap_poll_us = 1;
	if (idle_spin_count < 1)
		idle_spin_count = 1;

	// Guest virtual addresses, so hex: get_num_value only takes decimal.
	idle_pc_lo = strtoull(myCfg->get_text_value("idle_pc_lo", "0"), nullptr, 0);
	idle_pc_hi = strtoull(myCfg->get_text_value("idle_pc_hi", "0"), nullptr, 0);
	if (idle_pc_hi && idle_pc_hi <= idle_pc_lo)
	{
		printf("*** CPU%d *** idle_pc_hi must be above idle_pc_lo; idle PC window ignored\n", get_cpuid());
		idle_pc_lo = idle_pc_hi = 0;
	}
}

/**
 * Sleep an idle CPU until an interrupt, stop/reset request, or its deadline.
 * WTINT and automatic detection share the host wait and post-wake timer check.
 * The requested deadline is at most 1ms away and no later than CPU0's next
 * interval tick; host scheduling can still return late.
 *
 * MP naps need RULE_SPIN_KERNEL: Mach dispatches to an idle CPU with a plain
 * store to the word its idle loop polls, so no interrupt arrives. With an
 * armed idle watch (idle_mp_wake) another CPU's store to a polled line ends
 * the nap. Without one, idle_mp_nap_us opts in to timed naps, and each nap
 * can delay that dispatch by its full length.
 **/
void CAlphaCPU::idle_nap(bool detected)
{
	using namespace std::chrono;

	// Either route may nap: WTINT, or host-side detection.
	if (!idle_nap_enabled && idle_rule == RULE_NONE)
		return;
	const bool mp = cSystem && cSystem->get_cpu_num() > 1;
	const bool watched = mp && detected && m_idle_armed;
	if (mp && !(detected && idle_rule == RULE_SPIN_KERNEL && (watched || idle_mp_nap_us)))
		return;

	if (!idle_announced)
	{
		idle_announced = true;
		printf("*** CPU%d *** idle nap engaged ***\n", get_cpuid());
		fflush(stdout);   // stdout is block-buffered when captured by a service manager
	}
	m_idle_stat.naps++;

	const auto start = steady_clock::now();
	auto deadline = start + (mp && !watched ? microseconds(idle_mp_nap_us) : microseconds(1000));
	if (state.iProcNum == 0 && cSystem->has_interval_timer())
	{
		// A due tick still waits for the catch-up gap (service_interval_timer).
		auto fire = next_timer_fire;
		if (tick_last_fire + nanoseconds(tick_gap_ns) > fire)
			fire = tick_last_fire + nanoseconds(tick_gap_ns);
		if (fire < deadline)
			deadline = fire;
	}
	if (deadline <= start)
		m_idle_stat.late++;

	// Asleep, this CPU stores nothing: don't hold up another CPU's first LDx_L watch.
	{
		CSystem::JitExecutionPause pause(cSystem, state.iProcNum);
		for (;;)
		{
			// Register interest before checking work.
			const auto generation = m_idle_wake.generation();
			if (state.check_int || state.check_timers || StopThread
				|| (cSystem && cSystem->IsSystemResetRequested()))
			{
				m_idle_stat.cut_int++;
				break;
			}
			if (watched && cSystem->idle_watch_fired(state.iProcNum))
			{
				m_idle_stat.woke++;
				break;
			}
			if (steady_clock::now() >= deadline)
				break;
			if (m_idle_wake.wait_until(generation, deadline, microseconds(idle_nap_poll_us)))
				break;
		}
	}
	// Rearm from a fresh pass: the guest must see whatever ended the nap.
	if (watched)
	{
		cSystem->idle_watch_disarm(state.iProcNum);
		m_idle_armed = false;
	}
	if (idle_detect_debug)
		m_idle_stat.slept_ns += (u64) duration_cast<nanoseconds>(steady_clock::now() - start).count();
	// The wait releases its host locks before entering the system interrupt path.
	if (!StopThread && !(cSystem && cSystem->IsSystemResetRequested()))
		service_interval_timer(steady_clock::now());
}

// Guest RAM behind a data read, for idle_loop_trace. Uses only existing
// translations: no TB fill, fault or device access.
bool CAlphaCPU::idle_load_ram(u64 va, int bytes, u64* value, u64* phys)
{
	u64 pa;
	bool asm_bit;
	if (virt2phys(va, &pa, ACCESS_READ | NO_CHECK | FAKE, &asm_bit, 0))
		return false;
	const u64 offset = cSystem->ram_offset(pa);
	if (offset >= dram_size || (u64)bytes > dram_size - offset)
		return false;
	*value = cSystem->ReadMem(pa, bytes * 8, this);
	*phys = offset;
	return true;
}

// One idle_detect sample at a JIT dispatch, before the code at start_virt runs.
void CAlphaCPU::idle_detect_sample(u64 start_virt, const AlphaInstructionSource& sources)
{
	const u64 _ic = state.instruction_count;
	const auto observe = m_profile.idle.observe;
	const auto context = observe ? observe(*this) : AlphaIdleContext{};
	if (!context.available)
	{
		m_spin_hits = 0;
		m_spin_set_n = 0;
		m_ipl0_ier_known = false;
		if (m_idle_armed)
		{
			cSystem->idle_watch_disarm(state.iProcNum);
			m_idle_armed = false;
		}
		m_spin_ic = _ic;
		return;
	}
	const int _ipl = context.ipl;

	const bool _kernel = context.mode == 0 && !(start_virt & 1);   // Decoded kernel mode, not PALmode
	const bool _in_window = !idle_pc_hi
		|| (start_virt >= idle_pc_lo && start_virt < idle_pc_hi);

	// OSF user mode always runs at IPL 0, so its IER enables are the reference.
	if (idle_rule == RULE_SPIN_KERNEL && context.mode != 0 && !(start_virt & 1))
	{
		m_ipl0_eien = context.external_enables;
		m_ipl0_sien = context.software_enables;
		m_ipl0_ier_known = true;
	}
	if (idle_detect_debug)
	{
		const bool _sample = (_ic - m_spin_ic) >= idle_spin_min_instr;
		m_idle_stat.samples += _sample;
		m_idle_stat.kernel += _sample && _kernel;
		const auto _now = std::chrono::steady_clock::now();
		if (_now >= m_idle_stat_next)
		{
			if (m_idle_stat_next.time_since_epoch().count())
				printf("*** CPU%d *** idle stats 10s: samples=%llu kernel=%llu decided=%llu naps=%llu slept=%llums int_cut=%llu woke=%llu late=%llu last_reject=%s ***\n",
					get_cpuid(), (unsigned long long) m_idle_stat.samples, (unsigned long long) m_idle_stat.kernel,
					(unsigned long long) m_idle_stat.decided, (unsigned long long) m_idle_stat.naps,
					(unsigned long long) (m_idle_stat.slept_ns / 1000000), (unsigned long long) m_idle_stat.cut_int,
					(unsigned long long) m_idle_stat.woke,
					(unsigned long long) m_idle_stat.late, m_idle_stat.why ? m_idle_stat.why : "-");
			m_idle_stat = {};
			m_idle_stat_next = _now + std::chrono::seconds(10);
		}
	}

	if ((_ic - m_spin_ic) >= idle_spin_min_instr
		&& (idle_rule != RULE_SPIN_IPL3 || _ipl == 3)
		&& (idle_rule != RULE_SPIN_KERNEL || _kernel)
		&& _in_window)
	{
		int _slot = -1;
		for (int _i = 0; _i < m_spin_set_n; _i++)
			if (m_spin_set[_i] == start_virt)
			{
				_slot = _i;
				break;
			}
		if (_slot < 0)
		{
			// A new address breaks the run of consecutive repeated PCs.
			m_spin_hits = 0;
			if (m_spin_set_n < kSpinSetMax)
			{
				m_spin_loop[m_spin_set_n] = IDLE_LOOP_UNKNOWN;
				m_spin_set[m_spin_set_n++] = start_virt;
			}
			else
			{
				m_spin_set_n = 0;        // too wide to be a loop: start over
			}
		}
		else if (++m_spin_hits >= idle_spin_count)
		{
			m_spin_hits = idle_spin_count;   // saturate

			auto _read = [&](u64 va, u32* insn) {
				const auto view = sources.view(va);
				if (!view.contains(1))
					return false;
				*insn = view.word(0);
				return true;
			};
			const char* _why = nullptr;
			if (idle_rule == RULE_SPIN_KERNEL)
			{
				if (!m_ipl0_ier_known)
					_why = "no user-mode IPL 0 reference yet";
				else if (context.external_enables != m_ipl0_eien || context.software_enables != m_ipl0_sien)
					_why = "interrupt enables differ from IPL 0";
				else
				{
					u8& _loop = m_spin_loop[_slot];
					if (_loop == IDLE_LOOP_UNKNOWN)
						_loop = (u8) idle_loop_check(start_virt, _read, m_profile.idle);
					if (_loop == IDLE_LOOP_STORES)
						_why = "loop writes memory or leaves";
					else if (_loop == IDLE_LOOP_WALKS)
						_why = "loop reads through an advancing address";
					else if (_loop == IDLE_LOOP_CALLS)
						_why = "loop calls a function on every pass";
					else if (_loop == IDLE_LOOP_COMPUTES)
						_why = "loop branches only on computed values";
					else if (_loop == IDLE_LOOP_UNREADABLE)
						_why = "no short loop at this pc";
				}
			}

			// Firmware and early boot spins are expected; don't log them.
			m_idle_stat.decided++;
			if (_why)
				m_idle_stat.why = _why;
			if (_why && m_idle_armed)
			{
				cSystem->idle_watch_disarm(state.iProcNum);
				m_idle_armed = false;
			}
			if (_why && m_ipl0_ier_known && idle_detect_debug)
			{
				bool _shown = false;
				for (int _i = 0; _i < m_spin_rejected_n; _i++)
					_shown |= m_spin_rejected[_i] == start_virt;
				if (!_shown && m_spin_rejected_n < 64)
				{
					m_spin_rejected[m_spin_rejected_n++] = start_virt;
					u64 _at = 0;
					u32 _insn = 0;
					const int _loop = m_spin_loop[_slot];
					if (_loop != IDLE_LOOP_UNKNOWN && _loop != IDLE_LOOP_UNREADABLE)
						idle_loop_check(start_virt, _read, m_profile.idle, &_at);   // again, for the deciding instruction
					if (_at)
						_read(_at, &_insn);
					printf("*** CPU%d *** idle_detect rejected pc=%016llx: %s",
						get_cpuid(), (unsigned long long) start_virt, _why);
					if (_at)
						printf(" at %016llx insn=%08x", (unsigned long long) _at, _insn);
					printf(" (eien=%02x sien=%04x, IPL 0 eien=%02x sien=%04x) ***\n",
						context.external_enables, context.software_enables, m_ipl0_eien, m_ipl0_sien);
					fflush(stdout);
				}
			}
			else if (!_why)
			{
				// SMP idle watch: arm on this sample and nap on the next, so the
				// guest makes one pass that sees every store before the arm.
				bool _nap = true;
				if (idle_mp_wake && idle_rule == RULE_SPIN_KERNEL && !m_idle_armed
					&& cSystem->get_cpu_num() > 1)
				{
					u64 _lines[CSystem::kIdleWatchLines], _at = 0;
					auto _load = [&](u64 va, int bytes, u64* value, u64* phys) {
						return idle_load_ram(va, bytes, value, phys);
					};
					const int _n = idle_loop_trace(start_virt, &state.r[0], _read, _load,
						_lines, CSystem::kIdleWatchLines, &_at);
					m_idle_armed = _n > 0 && cSystem->idle_watch_arm(state.iProcNum, _lines, _n);
					_nap = !m_idle_armed;   // untraceable: timed nap if idle_mp_nap_us, else none
					// A trace can fail once and succeed later (work dispatched
					// mid-pass), so report the first of each outcome per PC.
					const u64 _key = start_virt | (m_idle_armed ? 0 : 2);
					bool _shown = false;
					for (int _i = 0; _i < m_spin_traced_n; _i++)
						_shown |= m_spin_traced[_i] == _key;
					if (idle_detect_debug && !_shown && m_spin_traced_n < 16)
					{
						m_spin_traced[m_spin_traced_n++] = _key;
						printf("*** CPU%d *** idle_detect pc=%016llx ", get_cpuid(), (unsigned long long) start_virt);
						if (m_idle_armed)
						{
							printf("watches %d lines:", _n);
							for (int _i = 0; _i < _n; _i++)
								printf(" %llx", (unsigned long long) (_lines[_i] << 6));
						}
						else
							printf("cannot watch its loop (trace stopped at %016llx, %d lines)",
								(unsigned long long) _at, _n);
						printf(" ***\n");
						fflush(stdout);
					}
				}
				bool _shown = false;
				for (int _i = 0; _i < m_spin_engaged_n; _i++)
					_shown |= m_spin_engaged[_i] == start_virt;
				if (!_shown && m_spin_engaged_n < (idle_detect_debug ? 8 : 1))
				{
					m_spin_engaged[m_spin_engaged_n++] = start_virt;
					// idle_nap's gate: with more than one CPU, only opted-in "tru64" naps.
					const char* _mp_off = nullptr;
					if (cSystem->get_cpu_num() > 1 && idle_rule != RULE_SPIN_KERNEL)
						_mp_off = "this idle_detect mode naps only with one CPU";
					else if (cSystem->get_cpu_num() > 1 && !idle_mp_wake && !idle_mp_nap_us)
						_mp_off = "more than one CPU needs idle_mp_wake";
					if (_mp_off)
						printf("*** CPU%d *** idle_detect found idle at pc=%016llx, not napping: %s ***\n",
							get_cpuid(), (unsigned long long) start_virt, _mp_off);
					else
						printf("*** CPU%d *** idle_detect engaged at pc=%016llx ipl=%d cm=%d eien=%02x sien=%04x ***\n",
							get_cpuid(), (unsigned long long) start_virt, _ipl, context.mode,
							context.external_enables, context.software_enables);
					fflush(stdout);
				}
				if (_nap)
					idle_nap(true);
			}
		}
	}
	else
	{
		m_spin_hits = 0;
		m_spin_set_n = 0;
		if (m_idle_armed && (_ic - m_spin_ic) >= idle_spin_min_instr)
		{
			cSystem->idle_watch_disarm(state.iProcNum);   // left the idle loop
			m_idle_armed = false;
		}
	}
	m_spin_ic = _ic;
}

// System interval-timer policy shared by both execution engines and idle paths.
// Jensen wires CPU IRQ2 to the 82357 NMI output (PB22H-KB, p. 9-8).
void CAlphaCPU::service_interval_timer(std::chrono::steady_clock::time_point now)
{
	if (state.iProcNum == 0 && cSystem->has_interval_timer())
	{
		if (now >= next_timer_fire)
		{
			const u64 period_ns = cSystem->interval_timer_period_ns();
			if (period_ns)
			{
				// Count-preserving, paced catch-up.
				if (now - tick_last_fire >= std::chrono::nanoseconds(tick_gap_ns))
				{
					cSystem->interval_timer_tick();
					tick_last_fire = now;
					tick_gap_ns = tick_next_gap_ns(period_ns);
					next_timer_fire += std::chrono::nanoseconds(period_ns);
					if (now - next_timer_fire > std::chrono::seconds(1))
						next_timer_fire = now;
				}
			}
			else
			{
				cSystem->interval_timer_tick();
				tick_last_fire = now;
				next_timer_fire = now + std::chrono::seconds(1);
			}
		}
	}
}

u64 CAlphaCPU::tick_next_gap_ns(u64 period_ns)
{
	tick_fire_idx++;
	const u32 ph = tick_fire_idx % 277;
	const u32 tri = (ph <= 138) ? ph : (277 - ph);
	tick_pace_lcg = tick_pace_lcg * 1664525u + 1013904223u;
	return period_ns / 2 + period_ns * tri / 400
		+ period_ns * ((tick_pace_lcg >> 24) & 0x3f) / 1024;
}

/**
 * tick_hold: the instruction-paced envelope (timer.max_instr_per_tick) is full and the
 * wall-clock interval tick is not due yet.  Hold this CPU thread until the tick time 
 * or CPU0 must fire comes. 
 **/
CAlphaCPU::TickHold CAlphaCPU::tick_hold(u64 period_ns)
{
	using namespace std::chrono;

	const u32 seq = tick_seen_seq;
	auto deadline = steady_clock::now() + nanoseconds(2 * period_ns);   // secondaries: backstop if CPU0 is late
	if (state.iProcNum == 0)
	{
		deadline = next_timer_fire;
		if (tick_last_fire + nanoseconds(tick_gap_ns) > deadline)
			deadline = tick_last_fire + nanoseconds(tick_gap_ns);
	}

	for (;;)
	{
		if (cSystem->get_tick_seq() != seq)
			return TickHold::Ticked;
		if (state.check_int || StopThread || cSystem->IsSystemResetRequested())
			return TickHold::Doorbell;
		const auto now = steady_clock::now();
		if (now >= deadline)
			return state.iProcNum == 0 ? TickHold::Ticked : TickHold::Expired;
		auto nap = deadline - now;
		if (nap > microseconds(100))
			nap = microseconds(100);
		std::this_thread::sleep_for(nap);
	}
}

u64 CAlphaCPU::read_ipr(u32 instruction, AlphaIPRReadDescriptor descriptor, u64 issue)
{
	if (descriptor.kind == AlphaIPRReadKind::IboxControl)
		return state.ibox_ctl;
	if (descriptor.kind == AlphaIPRReadKind::PalTemp)
	{
		const unsigned slot = descriptor.pal_temp_slot();
		if (slot == m_pal_temp_write.slot && issue == m_pal_temp_write.next_issue
		    && state.current_pc == m_pal_temp_write.next_pc)
			return m_pal_temp_write.old_value;
		return state.r[slot];
	}
	if (descriptor.kind == AlphaIPRReadKind::ExceptionAddress)
		return state.exc_addr;
	return m_profile.ipr_read.read(*this, instruction);
}

void CAlphaCPU::write_pal_temp(unsigned slot, u64 value, u64 issue)
{
	// 21064 HRM 4.6, restriction 1: a next-cycle HW_MFPR can read the old PAL_TEMP.
	m_pal_temp_write = {issue + 1, state.current_pc + 4, slot, state.r[slot]};
	state.r[slot] = value;
}

void CAlphaCPU::write_ipr(u32 instruction, u64 value, AlphaIPRWriteContext context)
{
	if (m_profile.ipr_write.indexed) {
		// The JIT emits HW_MTPR only in PAL blocks and may defer publishing current_pc.
		const bool pal_mode = context == AlphaIPRWriteContext::Compiled || (state.current_pc & 1);
		const auto kind = m_profile.ipr_write.describe(instruction, pal_mode);
		switch (kind) {
		case AlphaIPRWriteKind::InvalidateInstructionTb:
		case AlphaIPRWriteKind::InvalidateDataTb:
		case AlphaIPRWriteKind::InvalidateBothTbs:
			if (kind != AlphaIPRWriteKind::InvalidateDataTb) {
				state.ev4_itb_next[0] = state.ev4_itb_next[1] = 0; // ITBZAP and ITBIS reset both pointers (21064 HRM 5.2.8, 5.2.10).
				tbia(ACCESS_EXEC);
			}
			if (kind != AlphaIPRWriteKind::InvalidateInstructionTb) tbia(ACCESS_READ);
			return;
		case AlphaIPRWriteKind::InterruptClear:
			ev4_write_sl_clr(value, state.slr, state.pcr, state.crr);
			return;
		case AlphaIPRWriteKind::SoftwareInterruptRequest:
			state.sir = ev4_software_interrupts_from_write(value);
			kick_int_if_pending();
			return;
		case AlphaIPRWriteKind::AstInterruptRequest:
			state.astrr = ev4_ast_mask_from_write(value);
			kick_int_if_pending();
			return;
		case AlphaIPRWriteKind::AstInterruptEnable:
			state.aster = ev4_ast_mask_from_write(value);
			kick_int_if_pending();
			return;
		case AlphaIPRWriteKind::IboxControl: {
			if (instruction & 0x40) ev4_write_dtb_pte(value); // ABX selects DTB_PTE alongside ICCSR (21064 HRM 4.8.1).
			const u64 iccsr = ev4_iccsr_from_write(value);
#ifdef ES40_JIT
			if ((iccsr ^ state.ibox_ctl) & (kEv4IccsrAsnMask | kEv4IccsrMap)) {
				m_link_from = nullptr;
				jit_flush_blocks();
			}
#endif
			state.ibox_ctl = iccsr;
			if (context == AlphaIPRWriteContext::Compiled)
				sync_native_context();
			return;
		}
		case AlphaIPRWriteKind::AboxControl:
			configure_ev4_dcache(value);
			return;
		case AlphaIPRWriteKind::BcacheControl:
			configure_ev4_bcache(value);
			return;
		default:
			break;
		}
	}
	m_profile.ipr_write.write(*this, instruction, value, context);
}

void CAlphaCPU::set_current_mode(u32 mode, AlphaIPRWriteContext context)
{
	const int old_cm = state.cm;
	state.cm = static_cast<int>(mode);
#ifdef ES40_JIT
	if (state.cm != old_cm)
		jit_note_mode_change();
#else
	(void)old_cm;
#endif
	if (context == AlphaIPRWriteContext::Compiled)
		sync_native_context();
	else
		flush_data_page_cache();
}

void CAlphaCPU::set_cycle_counter(u32 counter, bool enabled)
{
#if defined(ES40_JIT) && defined(JIT_VERIFY)
	m_verify_cc_control = (static_cast<u64>(enabled) << 32) | counter;
	if (m_jit_vreplay) return; // Replay checks the write without restarting the reference clock.
#endif
	cc_last_sync = std::chrono::steady_clock::now();
	state.cc_ena = enabled;
	state.cc = counter;
	cc_last_read = state.cc;  /* counter rewritten: rebase the rpcc_read floor
                              epoch or the next read would jump/false-borrow
                              against the old counter value */
	cc_borrow = 0;
	cc_wall_remainder = 0;
}

AlphaPALAccessContext CAlphaCPU::pal_access_context() const
{
	const auto context = m_profile.pal.access_context;
	return context ? context(*this) : AlphaPALAccessContext{};
}

bool CAlphaCPU::handle_call_pal_override(u32 function)
{
	const auto handler = alpha_pal_call_override(m_profile.pal, function);
	return handler && handler(*this);
}

bool CAlphaCPU::handle_call_pal_compatibility(u32 function)
{
	const auto handler = m_profile.pal.call_pal_compatibility;
	return handler && handler(*this, function);
}

bool CAlphaCPU::instruction_pacing_enabled() const
{
	const auto enabled = m_profile.pal.instruction_pacing;
	return enabled && enabled(*this);
}

bool CAlphaCPU::pal_hardware_instruction_valid(u32 instruction) const
{
	const auto describe = m_profile.pal.hardware_instruction_access;
	const auto access = pal_access_context();
	return describe && alpha_pal_instruction_allowed(describe(instruction),
		(state.pc & 1) != 0, access.mode, access.hardware_enabled);
}

AlphaPALExceptionEntry CAlphaCPU::pal_exception_entry(AlphaPALException reason, u64 pc) const
{
	const auto describe = m_profile.pal.exception_entry;
	if (!describe)
		FAILURE(Configuration, "Missing CPU PAL exception policy");
	const auto entry = describe(reason, pc);
	if (!entry.valid)
		FAILURE(Configuration, "Unsupported CPU PAL exception");
	return entry;
}

u64 CAlphaCPU::pal_exception_offset(AlphaPALException reason) const
{
	// MMU calls keep their fault-state and lock handling - family vector 
	// is made selection here. GO_PAL uses the complete entry.
	return pal_exception_entry(reason, state.current_pc).offset;
}

void CAlphaCPU::enter_pal_exception(const AlphaPALExceptionEntry& entry)
{
	state.exc_addr = entry.saved_pc;
	set_pc(state.pal_base | entry.offset | U64(1));
	if (entry.clear_lock)
		cSystem->cpu_clear_lock(state.iProcNum);
}

void CAlphaCPU::enter_unaligned_exception()
{
	GO_PAL(AlphaPALException::Unaligned);
}

void CAlphaCPU::enter_native_call_pal(u32 function)
{
	const auto entry = m_profile.pal.call_pal_entry(function, state.current_pc, state.pc);
	state.exc_addr = entry.saved_pc;
	if (entry.write_link)
		state.r[m_pal_shadow_enabled ? entry.shadow_link_register : entry.link_register] = entry.return_pc;
	set_pc(state.pal_base | entry.offset);
}

/**
 * Constructor.
 **/
CAlphaCPU::CAlphaCPU(CConfigurator* cfg, CSystem* system, const AlphaCPUProfile& profile)
	: CSystemComponent(cfg, system), m_profile(profile), mySemaphore(0, 1)
{
#ifdef ES40_JIT
	// The JIT compiles PALcode like any other guest code; the HLE can't be used
	system->request_native_pal("JIT build");
#else
	if (!profile.pal.call_pal_compatibility)
		system->request_native_pal(cfg->get_myValue());
	else if (cfg->get_bool_value("palcode.vms.nohle", false))
	{
		char why[64];
		snprintf(why, sizeof(why), "palcode.vms.nohle set on %s", cfg->get_myName());
		system->request_native_pal(why);
	}
#endif
}

/**
 * Initialize the CPU.
 **/
void CAlphaCPU::init()
{
#if defined(ES40_JIT) && defined(JIT_VERIFY)
	if (!m_profile.cpu_state.verify.valid())
		FAILURE(Configuration, "Incomplete CPU verifier policy");
#endif
	memset(&state, 0, sizeof(state));
	m_pal_temp_write = {};
	m_ev4_biu = {};
	reset_idle_detector();
	if (m_profile.cpu_state.replaced)
		m_profile.cpu_state.replaced(*this);
	cc_last_read = 0;   // rpcc_read floor state tracks state.cc -- reset together
	cc_borrow = 0;
	cc_wall_remainder = 0;

	cpu_hz = myCfg->get_num_value("speed", true, cSystem->default_cpu_hz());
	idle_nap_enabled = myCfg->get_bool_value("idle_nap", false);
	m_unaligned_fixup = myCfg->get_bool_value("unaligned_fixup", true);
	load_idle_config();
	exit_on_pal_halt = myCfg->get_myParent()->get_bool_value("exit_on_pal_halt", false);

	// Instruction-paced interval-timer cap. 
	// Default = 1.25M, the 1024Hz-tick cadence of the fastest Alpha - 1.25GHz EV68)
	m_max_instr_per_tick = myCfg->get_num_value("timer.max_instr_per_tick", false, 1250000);
	if (const char* e = getenv("ES40_MAX_INSTR_PER_TICK"))
		m_max_instr_per_tick = (u64)atoll(e);

	vmspal_lle_enabled = cSystem->native_pal_requested();

	state.iProcNum = cSystem->RegisterCPU(this);

#ifdef ES40_JIT
	if (m_profile.jit_supported
		&& m_profile.instruction_fetch.supports_jit())
	{
		if (!m_jit) m_jit = new CJitEngine(m_profile, (int)state.iProcNum);
		m_jit->set_exit_slot(&m_jit_exit);
		// Tell the JIT the byte offsets (from `this`) of the fields its inline load
		// fast path reads, so compiled code can address them via [cpu + offset].
		CJitEngine::JitOffsets o;
		// Slot [0][0] of the read cache; the inline load adds dpc_index(va)*dpc_stride to reach
		// the indexed slot, so these are the base (slot 0) field offsets.
		o.dpc_valid = (uint32_t)((char*)&data_page_cache[0][0].valid - (char*)this);
		o.dpc_virt_page = (uint32_t)((char*)&data_page_cache[0][0].virt_page - (char*)this);
		o.dpc_phys_base = (uint32_t)((char*)&data_page_cache[0][0].phys_base - (char*)this);
		o.dpc_host_bias = (uint32_t)((char*)&data_page_cache[0][0].host_bias - (char*)this);
		o.dpc_cm = (uint32_t)((char*)&data_page_cache[0][0].cm - (char*)this);
		o.dpc_asn = (uint32_t)((char*)&data_page_cache[0][0].asn - (char*)this);
		o.dpc_stride = (uint32_t)sizeof(data_page_cache[0][0]);
		o.dpc_mask = (uint32_t)kDpcMask;
		o.dpc_write_row = (uint32_t)((char*)&data_page_cache[1][0] - (char*)&data_page_cache[0][0]);
		o.dpc_bank[0] = (uint32_t)((char*)&m_dpc_bank[0] - (char*)this);
		o.dpc_bank[1] = (uint32_t)((char*)&m_dpc_bank[1] - (char*)this);
		o.dpc_ll_watch_tag = (uint32_t)kDpcLLWatchTag;
		o.jit_pal_mode = (uint32_t)((char*)&m_jit_pal_mode - (char*)this);
		o.jit_mode_bit = (uint32_t)((char*)&m_jit_mode_bit - (char*)this);
		o.jit_asn = (uint32_t)((char*)&m_jit_asn - (char*)this);
		o.dram_ptr = (uint32_t)((char*)&dram_ptr - (char*)this);
		o.direct_ram_size = (uint32_t)((char*)&direct_ram_size - (char*)this);
		o.state_pc = (uint32_t)((char*)&state.pc - (char*)this);
		o.state_current_pc = (uint32_t)((char*)&state.current_pc - (char*)this);
		o.jit_budget = (uint32_t)((char*)&m_jit_budget - (char*)this);
		o.check_int = (uint32_t)((char*)&state.check_int - (char*)this);
		o.check_timers = (uint32_t)((char*)&state.check_timers - (char*)this);
		o.link_from = (uint32_t)((char*)&m_link_from - (char*)this);
		o.jit_exit = (uint32_t)((char*)&m_jit_exit - (char*)this);
		o.jit_fp_enabled = (uint32_t)((char*)&m_jit_fp_enabled - (char*)this);
		o.exc_sum = (uint32_t)((char*)&state.exc_sum - (char*)this);
		o.f_base = (uint32_t)((char*)&state.f[0] - (char*)this);
		o.f_from_r = (uint32_t)(offsetof(decltype(state), f) - offsetof(decltype(state), r));
		o.fpcr = (uint32_t)((char*)&state.fpcr - (char*)this);
		o.exc_addr = (uint32_t)((char*)&state.exc_addr - (char*)this);
#ifdef JIT_VERIFY
		o.issue_base = (uint32_t)((char*)&m_verify_issue_base - (char*)this);
#else
		o.issue_base = (uint32_t)((char*)&state.instruction_count - (char*)this);
#endif
		o.pal_temp_next_issue = (uint32_t)((char*)&m_pal_temp_write.next_issue - (char*)this);
		o.pal_temp_next_pc = (uint32_t)((char*)&m_pal_temp_write.next_pc - (char*)this);
		o.pal_temp_slot = (uint32_t)((char*)&m_pal_temp_write.slot - (char*)this);
		o.pal_temp_old = (uint32_t)((char*)&m_pal_temp_write.old_value - (char*)this);
		o.pal_base = (uint32_t)((char*)&state.pal_base - (char*)this);
		o.pal_shadow_enabled = (uint32_t)((char*)&m_pal_shadow_enabled - (char*)this);
		o.mm_stat = (uint32_t)((char*)&state.mm_stat - (char*)this);
		o.fault_va = (uint32_t)((char*)&state.fault_va - (char*)this);
		// CPU-resident helper table:
		{
			const CJitEngine::HelperSet ht = {
				(void*)&CAlphaCPU::jit_read,        (void*)&CAlphaCPU::jit_write,
				(void*)&CAlphaCPU::jit_opcdec,      (void*)&CAlphaCPU::jit_hw_mfpr,
				(void*)&CAlphaCPU::jit_read_phys,   (void*)&CAlphaCPU::jit_hw_mtpr,
				(void*)&CAlphaCPU::jit_write_phys,  (void*)&CAlphaCPU::jit_indirect,
				(void*)&CAlphaCPU::jit_read_locked, (void*)&CAlphaCPU::jit_stc,
				(void*)&CAlphaCPU::jit_misc,        (void*)&CAlphaCPU::jit_read_vpte, (void*)&CAlphaCPU::jit_read_wchk,
				(void*)&CAlphaCPU::jit_itof,        (void*)&CAlphaCPU::jit_ftoi,
				(void*)&CAlphaCPU::jit_fltl,
				(void*)&CAlphaCPU::jit_fp_read,     (void*)&CAlphaCPU::jit_fp_write,
				(void*)&CAlphaCPU::jit_fltv,        (void*)&CAlphaCPU::jit_clear_lock };
			static_assert(sizeof(ht) == sizeof(m_jit_helper_tab),
				"m_jit_helper_tab must match HelperSet exactly (the JIT indexes it as void*[])");
			memcpy(m_jit_helper_tab, &ht, sizeof(ht));
			o.helpers = (uint32_t)((char*)&m_jit_helper_tab[0] - (char*)this);
		}
		m_jit->set_offsets(o);
	}
#endif

	state.wait_for_start = (state.iProcNum == 0) ? false : true;
	icache_enabled = true;
	flush_icache();

	tbia(ACCESS_READ);
	tbia(ACCESS_EXEC);

	if (m_profile.reset.initialize)
		m_profile.reset.initialize(*this);
	sync_register_bank();

#if defined(IDB)
	bListing = false;
#endif
	myThread = 0;

	cc_large = 0;
	prev_cc = 0;
	start_cc = 0;
	prev_time = 0;
	prev_icount = 0;
	start_icount = 0;

	start_time = std::chrono::steady_clock::now();
	next_timer_fire = start_time;

#if defined(CONSTANT_TIME_FACTOR)
	cc_per_instruction = CONSTANT_TIME_FACTOR;
#else
	cc_per_instruction = 70;
#endif

	refresh_ram_mapping();

	instruction_fetch_event(AlphaInstructionFetchEvent::Initialize);

	printf("%s(%d): $Id$\n",
		devid_string, state.iProcNum);
	if (state.iProcNum == 0 && cSystem->has_interval_timer())
	{
		if (m_max_instr_per_tick)
			printf("%s: interval timer paced to %" PRIu64 " guest instr/tick\n",
				devid_string, m_max_instr_per_tick);
		else
			printf("%s: interval timer wall-clock only (instruction pacing disabled)\n", devid_string);
	}
}

void CAlphaCPU::configure_ev4_bcache(u64 value)
{
	m_ev4_bcache.control = value & Ev4Bcache::control_mask;
	update_ev4_cache_limit();
}

void CAlphaCPU::refresh_ram_mapping()
{
	dram_ptr = cSystem->ram_data();
	dram_size = U64(1) << cSystem->get_memory_bits();
	flush_data_page_cache();
	update_ev4_cache_limit();
}

void CAlphaCPU::configure_ev4_dcache(u64 value, bool flush)
{
	const u64 changed = m_ev4_dcache.control ^ value;
	m_ev4_dcache.control = value & Ev4Dcache::control_mask;
#if defined(ES40_JIT) && defined(JIT_VERIFY)
	if (m_jit_vreplay) flush = false;
#endif
	// 21064 HRM Table 5-10: clearing DC_ENA flushes validity; DC_FHIT still overrides it.
	if (flush && !(value & Ev4Dcache::enable)) m_ev4_dcache.invalidate();
	if (changed & (Ev4Dcache::spe_1 | Ev4Dcache::spe_2 | Ev4Dcache::dtb_rr)) flush_data_page_cache();
	update_ev4_cache_limit();
}

void CAlphaCPU::update_ev4_cache_limit()
{
	// After disabling the Dcache, the next data access must still clear DC_HIT.
	const u64 limit = ((m_ev4_bcache.control & 1) || m_ev4_dcache.active() ||
	                   (state.dc_stat & Ev4Dcache::dc_hit)) ? 0 : cSystem->linear_ram_size();
	if (direct_ram_size != limit)
	{
		direct_ram_size = limit;
		flush_data_page_cache();
	}
}

void CAlphaCPU::ResetForSystemReset()
{
	const int savedProcNum = state.iProcNum;
	const u64 retained_ibox = state.ibox_ctl & m_profile.reset.retained_ibox_bits;
	const u8 retained_xmit = state.ev4_sl_xmit; // Chip reset does not initialize TMT (21064 HRM Fig. 6-4).
	m_ev4_bcache = {};
	m_ev4_dcache = {};

	if (m_idle_armed)
		cSystem->idle_watch_disarm(savedProcNum);   // the memset clears iProcNum
	m_idle_armed = false;
	memset(&state, 0, sizeof(state));
	state.ibox_ctl = retained_ibox;
	state.ev4_sl_xmit = retained_xmit;
	m_pal_temp_write = {};
	reset_idle_detector();
	if (m_profile.cpu_state.replaced)
		m_profile.cpu_state.replaced(*this);
	cc_last_read = 0;   // rpcc_read floor state tracks state.cc -- reset together
	cc_borrow = 0;
	cc_wall_remainder = 0;
	state.iProcNum = savedProcNum;

	cpu_hz = myCfg->get_num_value("speed", true, cSystem->default_cpu_hz());
	idle_nap_enabled = myCfg->get_bool_value("idle_nap", false);
	m_unaligned_fixup = myCfg->get_bool_value("unaligned_fixup", true);
	load_idle_config();
	exit_on_pal_halt = myCfg->get_myParent()->get_bool_value("exit_on_pal_halt", false);
	m_max_instr_per_tick = myCfg->get_num_value("timer.max_instr_per_tick", false, 1250000);
	if (const char* e = getenv("ES40_MAX_INSTR_PER_TICK"))
		m_max_instr_per_tick = (u64)atoll(e);
	tick_last_icount = 0;
	tick_seen_seq = 0;

	state.wait_for_start = (state.iProcNum == 0) ? false : true;
	icache_enabled = true;
	flush_icache();

	tbia(ACCESS_READ);
	tbia(ACCESS_EXEC);

	if (m_profile.reset.initialize)
		m_profile.reset.initialize(*this);
	sync_register_bank();

	myThread = 0;

	cc_large = 0;
	prev_cc = 0;
	start_cc = 0;
	prev_time = 0;
	prev_icount = 0;
	start_icount = 0;

	start_time = std::chrono::steady_clock::now();
	next_timer_fire = start_time;

#if defined(CONSTANT_TIME_FACTOR)
	cc_per_instruction = CONSTANT_TIME_FACTOR;
#else
	cc_per_instruction = 70;
#endif

	refresh_ram_mapping();

	instruction_fetch_event(AlphaInstructionFetchEvent::Initialize);
}

void CAlphaCPU::start_threads()
{
	char  buffer[5];
	mySemaphore.tryWait(1);
	if (!myThread)
	{
		sprintf(buffer, "cpu%d", state.iProcNum);
		myThread = new CThread(buffer);
		printf(" %s", myThread->getName().c_str());
		StopThread = false;
		myThread->setPriority(CThread::PRIO_HIGHEST);
		myThread->start(*this);
	}
}

void CAlphaCPU::stop_threads()
{
	StopThread = true;
	wake_idle();
	if (myThread)
	{
		try {
			mySemaphore.set();
		}
		catch (const std::overflow_error&) {
			// Already signaled
		}
		printf(" %s", myThread->getName().c_str());
		myThread->join();
		delete myThread;
		myThread = 0;
	}

	mySemaphore.tryWait(1);
}

u64 CAlphaCPU::read_fpcr_arch() const {
	return m_profile.fpcr.read(state.fpcr);
}

void CAlphaCPU::write_fpcr_arch(u64 arch_val) {
	state.fpcr = m_profile.fpcr.write(arch_val);
}

void CAlphaCPU::record_cvtql_overflow()
{
	const auto update = m_profile.fpcr.cvtql_overflow;
	if (update) write_fpcr_arch(update(state.fpcr));
}

/**
 * Destructor.
 **/
CAlphaCPU::~CAlphaCPU()
{
	stop_threads();
}

#if defined(IDB)
char    dbg_string[1000];
#if !defined(LS_MASTER) && !defined(LS_SLAVE)
char* dbg_strptr;
#endif

/**
 * \brief Do whatever needs to be done to a debug-string.
 *
 * Used in IDB-mode to handle the disassembly- string. In es40_idb, it is
 * written to the standard output.
 *
 * \param s       Pointer to the debug string.
 **/
void handle_debug_string(char* s)
{
#if defined(LS_SLAVE) || defined(LS_MASTER)

	//    lockstep_compare(s);
	*dbg_strptr++ = '\n';
	*dbg_strptr = '\0';
#else
	if (*s)
		printf("%s\n", s);
#endif
}
#endif
#if defined(MIPS_ESTIMATE)

// MIPS_INTERVAL must take longer than 1 second to execute
// or estimate will generate a divide-by-zero error
#define MIPS_INTERVAL 0xfffffff
static time_t saved = 0;
static u64    count;
static double min_mips = 999999999999999.0;
static double max_mips = 0.0;
#include <time.h>
#endif

// ASN switch: only edges out of global blocks can hold a wrong-ASN successor.
void CAlphaCPU::jit_note_asn_change()
{
#ifdef ES40_JIT
	sync_instruction_context();
	if (m_jit)
		m_jit->note_asn_change();
#endif
}

// Compiled successors must validate instruction permissions again in a new mode.
void CAlphaCPU::jit_note_mode_change()
{
#ifdef ES40_JIT
	sync_instruction_context();
	if (m_jit)
		m_jit->note_mode_change();
	m_link_from = nullptr;
#endif
}

#ifdef ES40_JIT
// LoadROM drives CPU 0 before its thread exists, using the profile's selected
// execution path even in a JIT build.
void CAlphaCPU::jit_step(int budget)
{
#if defined(ES40_JIT_X64)
	if (m_jit) CJitEngine::serialize_code();
#endif
	jit_run(budget);
}

#if defined(JIT_REGPROF) && defined(_WIN32)
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#include <algorithm>
#include <map>
#include <string>

void CAlphaCPU::jit_sampler_start()
{
	DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m_host_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
	m_samples = new uint64_t[5u * (1u << 18)];
	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
	SymInitialize(GetCurrentProcess(), nullptr, TRUE);
	HANDLE h = (HANDLE) m_host_thread;
	m_sampler = std::thread([this, h]() {
		for (;;)
		{
			Sleep(1);
			if (SuspendThread(h) == (DWORD) -1) continue;
			CONTEXT ctx; ctx.ContextFlags = CONTEXT_CONTROL;
			if (GetThreadContext(h, &ctx))
			{
				const uint32_t n = m_nsamples.load(std::memory_order_relaxed);
				if (n < (1u << 18))
				{
					uint64_t* rec = &m_samples[5u * n];
					rec[0] = ctx.Rip;
					SIZE_T got = 0;
					if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID) ctx.Rsp, &rec[1], 4 * sizeof(uint64_t), &got) || got < 4 * sizeof(uint64_t))
						rec[1] = rec[2] = rec[3] = rec[4] = 0;
					m_nsamples.store(n + 1, std::memory_order_relaxed);
				}
			}
			ResumeThread(h);
		}
	});
	m_sampler.detach();
	printf("[JIT][SAMPLER][CPU%d] host RIP sampler on (1 kHz)\n", get_cpuid());
}

void CAlphaCPU::jit_sampler_report()
{
	const uint32_t n = m_nsamples.load(std::memory_order_relaxed);
	if (n < 100) return;
	std::vector<CJitEngine::HostRange> tab;
	m_jit->host_code_table(tab);
	std::sort(tab.begin(), tab.end(), [](const CJitEngine::HostRange& a, const CJitEngine::HostRange& b) { return a.start < b.start; });
	std::map<uint32_t, uint32_t> blk;                 // block idx -> samples
	std::map<uint64_t, uint32_t> blk_off;             // (idx<<20 | offset) -> samples
	std::map<std::string, uint32_t> sym;              // symbol -> samples
	std::map<std::string, uint32_t> symc;             // symbol <- caller -> samples
	uint32_t in_jit = 0, other = 0;
	auto name_of = [](uint64_t addr, char* out, size_t cap) -> bool {
		char buf[sizeof(SYMBOL_INFO) + 256]; SYMBOL_INFO* si = (SYMBOL_INFO*) buf;
		si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 255;
		DWORD64 disp = 0;
		if (!SymFromAddr(GetCurrentProcess(), addr, &disp, si)) return false;
		snprintf(out, cap, "%s", si->Name); return true;
	};
	for (uint32_t i = 0; i < n; ++i)
	{
		const uint64_t* rec = &m_samples[5u * i];
		const uint64_t rip = rec[0];
		auto it = std::upper_bound(tab.begin(), tab.end(), rip, [](uint64_t v, const CJitEngine::HostRange& r) { return v < r.start; });
		if (it != tab.begin() && (--it)->start <= rip && rip < it->start + it->size)
		{
			in_jit++; blk[it->idx]++; blk_off[((uint64_t) it->idx << 20) | (rip - it->start)]++;
			continue;
		}
		other++;
		char nm[256];
		if (!name_of(rip, nm, sizeof(nm))) snprintf(nm, sizeof(nm), "?%llx", (unsigned long long) (rip >> 12));
		sym[nm]++;
		char caller[256] = "?";
		for (int k = 1; k <= 4; ++k)   // first stack word that names a different function
		{
			char c[256];
			if (rec[k] && name_of(rec[k], c, sizeof(c)) && strcmp(c, nm) != 0) { snprintf(caller, sizeof(caller), "%s", c); break; }
		}
		char key[520]; snprintf(key, sizeof(key), "%s <- %s", nm, caller);
		symc[key]++;
	}
	m_nsamples.store(0, std::memory_order_relaxed);
	printf("[JIT][SAMPLER][CPU%d] %u samples: JIT code %.1f%% | C++ %.1f%%\n", get_cpuid(), n, 100.0 * in_jit / n, 100.0 * other / n);
	std::vector<std::pair<uint32_t, std::string>> rows;
	for (auto& kv : sym) rows.push_back({ kv.second, kv.first });
	std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.first > b.first; });
	for (size_t i = 0; i < rows.size() && i < 14; ++i)
		printf("[JIT][SAMPLER][CPU%d]   %5.1f%%  %s\n", get_cpuid(), 100.0 * rows[i].first / n, rows[i].second.c_str());
	rows.clear();
	for (auto& kv : symc) rows.push_back({ kv.second, kv.first });
	std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.first > b.first; });
	for (size_t i = 0; i < rows.size() && i < 10; ++i)
		printf("[JIT][SAMPLER][CPU%d]   %5.1f%%  %s\n", get_cpuid(), 100.0 * rows[i].first / n, rows[i].second.c_str());
	printf("[JIT][SAMPLER][CPU%d] dpc: %llu flushes | helper misses empty %llu, conflict %llu, cm/asn %llu\n", get_cpuid(),
		(unsigned long long) m_dpc_flushes, (unsigned long long) m_dpc_miss[0], (unsigned long long) m_dpc_miss[1], (unsigned long long) m_dpc_miss[2]);
	m_dpc_flushes = 0; m_dpc_miss[0] = m_dpc_miss[1] = m_dpc_miss[2] = 0;
	std::vector<std::pair<uint32_t, uint32_t>> brows;
	for (auto& kv : blk) brows.push_back({ kv.second, kv.first });
	std::sort(brows.begin(), brows.end(), [](auto& a, auto& b) { return a.first > b.first; });
	for (size_t i = 0; i < brows.size() && i < 12; ++i)
	{
		const CJitEngine::JitBlock& b = m_jit->block_at(brows[i].second);
		printf("[JIT][SAMPLER][CPU%d]   %5.1f%%  block tag=%016llx prefix=%u csz=%u offs:", get_cpuid(), 100.0 * brows[i].first / n,
			(unsigned long long) b.tag, b.prefix_len, b.rp_csz);
		std::vector<std::pair<uint32_t, uint32_t>> offs;
		for (auto& kv : blk_off) if ((uint32_t) (kv.first >> 20) == brows[i].second) offs.push_back({ kv.second, (uint32_t) (kv.first & 0xfffff) });
		std::sort(offs.begin(), offs.end(), [](auto& a, auto& b) { return a.first > b.first; });
		for (size_t k = 0; k < offs.size() && k < 6; ++k) printf(" +%x(%u)", offs[k].second, offs[k].first);
		printf("\n");
	}
}
#endif

void CAlphaCPU::jit_flush_blocks()
{
	if (m_jit)
		m_jit->flush();
}

// ASM-bit-clear icache flush (process/ASN switch, ITB_IAP): keep the global PAL blocks compiled
// instead of recompiling them on every such flush (the dominant JIT cost in PAL-heavy code).
void CAlphaCPU::jit_flush_blocks_asm()
{
	if (m_jit)
		m_jit->flush_non_global();
}

void CAlphaCPU::jit_run(int budget)
{
	if (budget <= 0)
		return;
	CSystem::JitExecutionGuard execution(cSystem, state.iProcNum);
	// CPU registration is complete by execution time, unlike construction of
	// CPU0's JIT. SMP stores must use the shared RAM reservation protocol.
	if (m_jit) m_jit->set_smp_memory(cSystem->get_cpu_num() > 1, cSystem->ll_buckets(),
		cSystem->ll_watch_data());

	// Relative to the caller's budget, so no magic number here.
	if (m_jit && idle_rule != RULE_NONE && idle_spin_min_instr == 0)
		idle_spin_min_instr = (u64) budget * 3 / 4;

	if (m_jit) m_jit->reclaim_if_pending();   // deferred code reclaim, here at a safe point (no compiled frame live)
	const auto batch_now = std::chrono::steady_clock::now();
	cc_last_sync += std::chrono::nanoseconds(g_diag_excluded_ns);   // keep device-diagnostic print stalls out of the RPCC (diag_rpcc.h)
	g_diag_excluded_ns = 0;
	// Wall-clock RPCC: advance the cycle counter by real elapsed time * cpu_hz (when enabled) so
	// it tracks the configured CPU frequency no matter how fast/bursty the JIT runs. The helper
	// caps (not drops) odd deltas at 1s: dropping made the cc run slow through early-boot
	// device-init stalls, and SRM's cycles-per-tick calibration locked that in as a
	// too-low CPU speed (the 357MHz bug).
	sync_cc_wallclock();

	service_interval_timer(batch_now);
	budget = cSystem->service_device_deadlines(batch_now, budget);

	// Instruction-paced interval-tick envelope, for EVERY CPU.
	// A CPU that retires the envelope before the wall-clock tick is due shall sleep until
	// the correct tick time, the cpu should never receive early/extra. 
	// The RPCC/cycle counter is unaffected (it stays wall-clock accurate via sync_cc_wallclock).
	const u64 pace_period_ns = (m_max_instr_per_tick && instruction_pacing_enabled())
		? cSystem->interval_timer_period_ns() : 0;   // 0 = pacing off, or the guest hasn't programmed the tick yet
	if (pace_period_ns)
	{
		const u64 ic = state.instruction_count;
		const u32 seq = cSystem->get_tick_seq();
		if (seq != tick_seen_seq)
		{
			tick_seen_seq = seq;
			tick_last_icount = ic;
		}
		else if ((ic - tick_last_icount) >= m_max_instr_per_tick)
		{
			switch (tick_hold(pace_period_ns))
			{
			case TickHold::Ticked:     // landed, or CPU0 fires it on re-entry: the window re-opens there
				return;
			case TickHold::Expired:    // secondary, CPU0 late: re-open the window rather than starve
				tick_last_icount = ic;
				break;
			case TickHold::Doorbell:   // interrupt/stop/reset: run this batch, hold again next entry
				break;
			}
		}
	}

	// A profile or fetch contract without JIT support uses the same clock/timer
	// dispatch envelope, without discovering blocks through the legacy source path.
	if (!m_jit)
	{
		while (budget > 0)
		{
			// LoadROM also steps after reset, before start_threads clears StopThread.
			if ((myThread && StopThread) || (cSystem && cSystem->IsSystemResetRequested()))
				break;
			execute(); // One instruction attempt per call in an ES40_JIT build.
			--budget; // Fetch faults still consume an attempt.
		}
		return;
	}

	const auto sources = instruction_sources();
	while (budget > 0)
	{
		// Wake CPUs napping on a line this CPU's last chain stored to.
		cSystem->idle_watch_poll(state.iProcNum);
		const u64 start_virt = state.pc;
		const bool start_pal_shadow = (start_virt & 1) && m_pal_shadow_enabled;

		if (m_profile.instruction_fetch.prepare_dispatch)
			m_profile.instruction_fetch.prepare_dispatch(*this);
		const auto start_access = m_profile.mmu_address.access(*this, ACCESS_EXEC);
		const u32 start_asn = (u32)start_access.asn;

		// Host-side idle detection (JIT only, off by default). A qualifying
		// sample follows at least 3/4 of the initial dispatch budget's work;
		// repeated PCs suggest a loop, but do not prove that it is idle.
		// The VMS rule samples IPL here, not throughout the preceding work.
		// False positives can repeatedly delay useful computation. Each nap
		// requests at most 1ms, bounded by the next timer deadline, and is
		// interruptible; host scheduling can still return late.
		if (idle_rule != RULE_NONE)
			idle_detect_sample(start_virt, sources);

		// Observe the family's executable source identity without fetching or faulting.
		const auto source = probe_instruction_source(start_virt);
		const u64 start_phys = source.physical;
		const bool start_asm = source.asm_global;
		const bool have_phys = source.valid;

#if defined(JIT_TRACES) || defined(JIT_VERIFY)
		auto live_exec_matches = [&](u64 pc, u64 identity, bool global) -> bool {
			const auto mapping = probe_instruction_source(pc);
			return mapping.valid && mapping.physical == identity && mapping.asm_global == global;
		};
		auto trace_segs_live = [&](const CJitEngine::TraceFragment* tf) -> bool {
			for (uint32_t s = 0; s < tf->n_segs; ++s) {
				const auto& seg = tf->segs[s];
				if (!instruction_source_can_chain(seg.guest_pc)
					|| !live_exec_matches(seg.guest_pc, seg.phys_pc, seg.asm_global)) {
					m_jit->note_trace_stale();
					return false;
				}
			}
			return true;
		};
#endif

		// Trace tier: gated lookup BEFORE the block cache. In non-debug release a hot trace runs
		// straight through and side-exits back here with state.pc set, then `continue`; the block
		// cache stays the universal fallback. Under JIT_VERIFY the production run is gated OFF,
		// traces still FORM (below), but they're exercised + compared inside the block verify (next
		// stage) rather than driving execution unchecked.
#if !defined(JIT_VERIFY) && defined(JIT_TRACES)
		// Same run-gates as the block path below: a compiled trace has no per-instruction interrupt
		// poll, so DON'T enter it while an interrupt/timer is pending (the interpreter must service it,
		// or the CPU livelocks -> OS sanity-timer bugcheck), nor a PALmode trace without shadowing, nor one
		// that would overrun the budget. JIT_TRACES-off builds compile the whole hook away.
		if (have_phys && !(start_virt & 1) && m_jit->traces_enabled()
			&& !state.check_int && !state.check_timers)
		{
			CJitEngine::TraceFragment* t = m_jit->trace_lookup(start_virt, start_asn);
			if (t && t->underrun >= 64) { m_jit->demote_trace(t); t = nullptr; }   // R3b: stopped looping -> net tax
			if (t && (int)t->n_instr <= budget && (!(t->head_tag & 1) || m_pal_shadow_enabled)
				&& m_jit->trace_ok(t, start_phys, sources) && trace_segs_live(t))
			{
				// chain-in: a predecessor's exit missed here and the trace is validated (vgen just
				// re-stamped) -- patch its slots with the trace's chained entry so the edge lands
				// in-frame next time. Hook-before-block ordering makes traces win the patch.
				if (m_link_from) { m_jit->note_link_bail();
					if (t->chain_entry && instruction_source_can_chain(t->head_tag))
						m_jit->patch_edge(m_link_from, t->head_tag, t->vgen, t->chain_entry, t->asm_global);
					m_link_from = nullptr; }
				m_jit_budget = budget;   // ceiling for the trace (its loads/bails honor it like a block)
#ifdef JIT_STATS
				const uint64_t _trace_t0 = jit_rdtsc();
#endif
				sync_native_context();
				const u32 done = ((CJitEngine::JitFn)t->code)(this, &state.r[0]);
#ifdef JIT_STATS
				const uint64_t _trace_tsc = jit_rdtsc() - _trace_t0;
#endif
				state.r[31] = 0;
				instruction_fetch_event(AlphaInstructionFetchEvent::CompiledExit);      // the trace wrote state.pc natively; drop the stale cursor
				state.instruction_count += done;
				cc_large += (u64)done * cc_per_instruction;
				budget -= done;
#ifdef JIT_STATS
				cc_last_sync += std::chrono::nanoseconds(m_jit->note_exec(done, 0, _trace_tsc, 0));
				m_jit->trace_entered();
				if (done < (u32)t->n_instr) m_jit->trace_exited();   // ran fewer than the trace's first-pass span -> a side-exit/underrun
#endif
				if (done > 0) continue;  // progress: re-dispatch at the trace's exit PC
			}
		}
#endif

		// Hot path: virtual+ASN lookup, phys-validated (skipped on a translation miss).
		CJitEngine::JitBlock* b = have_phys
			? m_jit->lookup(start_virt, start_asn, start_pal_shadow) : nullptr;
		if (have_phys && !b)   // lazy-flushed survivor? hash-revalidate in place (no interpreted pass)
			b = m_jit->revalidate_flushed(start_virt, start_asn, start_pal_shadow,
				start_phys, sources);

		// A valid block whose phys no longer matches = a page remap the virtual key can't see.
		// The cold path below re-records it; log it -- it's the smoking gun for stale-chain bugs.
		if (b && b->code && b->phys != start_phys)
		{
			static int n_stale = 0;
			if (n_stale++ < 20)
				printf("[JIT][CPU%d] DISPATCH STALE: pc=%016llx block_phys=%016llx live_phys=%016llx\n",
					(int)state.iProcNum, (unsigned long long) start_virt,
					(unsigned long long) b->phys, (unsigned long long) start_phys);
		}

		// Run the compiled safe prefix natively when available. A pending interrupt
		// is deliverable only outside PALmode (execute() applies the same rule), while
		// delayed timers still require the interpreter's per-instruction poll.
		if (b && b->code && b->phys == start_phys && b->asm_global == start_asm
			&& (int)b->prefix_len <= budget
			&& (!state.check_int || (b->tag & 1)) && !state.check_timers
			&& (!(b->tag & 1) || b->pal_shadow == m_pal_shadow_enabled))
		{
			b->vgen = m_jit->vgen();   // phys validated + lookup proved flush-fresh: refresh the chain epoch
			m_jit->authorize_native(b, (uint32_t)start_access.mode);
#ifdef JIT_TRACES
			// after a block has dispatched 8x, promote it to a single-block trace (a
			// future trace head). Dispatch-counted for now -- it undercounts chained loops, but they
			// still surface here when a chain breaks
			if (!(b->tag & 1) && m_jit->traces_enabled() && ++b->hot == 8
				&& instruction_source_can_chain(b->tag) && !m_jit->trace_lookup(start_virt, start_asn))
			{
				const CJitEngine::HelperSet hs = {
					(void*)&CAlphaCPU::jit_read,        (void*)&CAlphaCPU::jit_write,
					(void*)&CAlphaCPU::jit_opcdec,      (void*)&CAlphaCPU::jit_hw_mfpr,
					(void*)&CAlphaCPU::jit_read_phys,   (void*)&CAlphaCPU::jit_hw_mtpr,
					(void*)&CAlphaCPU::jit_write_phys,  (void*)&CAlphaCPU::jit_indirect,
					(void*)&CAlphaCPU::jit_read_locked, (void*)&CAlphaCPU::jit_stc,
					(void*)&CAlphaCPU::jit_misc,        (void*)&CAlphaCPU::jit_read_vpte, (void*)&CAlphaCPU::jit_read_wchk,
					(void*)&CAlphaCPU::jit_itof,        (void*)&CAlphaCPU::jit_ftoi,
					(void*)&CAlphaCPU::jit_fltl,
					(void*)&CAlphaCPU::jit_fp_read,     (void*)&CAlphaCPU::jit_fp_write,
					(void*)&CAlphaCPU::jit_fltv,        (void*)&CAlphaCPU::jit_clear_lock };
				// Loop/superblock FUSION: follow each block's STATIC taken branch target, growing the trace,
				// until the chain branches back to the head (compile_trace then closes the loop) or hits a
				// non-branch / non-live target / a non-head cycle / the segment cap. Works under verify too
				// (b->link is only set by production chaining).
				// 
				// form LOOP traces only -- a closed back-edge is the one shape with an advantage
				// over block chains (in-trace iteration + the spike's per-trace pins).
				// 
				// Linear traces duplicated block work (I-cache) and varying-successor heads (DCL
				// dispatch) formed pure side-exit taxes. Non-closing heads pay this scan once (hot
				// fires at exactly 8) and never re-form.
				static constexpr bool TraceLoopsOnly = true;
				CJitEngine::JitBlock* blist[CJitEngine::kMaxTraceSegs] = { b };
				u32 nb = 1;
				bool closes = false;
				// link-guided fusion: computed jumps (0x1a JMP/JSR/RET only -- no mode/state
				// change) follow the block's own hottest OBSERVED successor; the inter-block guard
				// (R10 == fused tag) is exactly the return-address speculation check. Lets loops
				// containing calls close (the common real-world hot-loop shape).
				static constexpr bool TraceLinkFusion = true;
				for (CJitEngine::JitBlock* cur = b; nb < CJitEngine::kMaxTraceSegs; ) {
				  u32 lop;
				  if (!cur->prefix_len || !sources.read_word(cur->tag, cur->phys,
				      cur->asm_global, cur->prefix_len - 1, lop)) break;
				  // Retired or faulting branches have no trace edge.
				  if (m_profile.retires_instruction_at_decode(lop)
				      || m_profile.requires_fen_at_decode(lop)) break;
				  const u32 lopc = lop >> 26;
				  u64 spc = 0;
				  if (lopc >= 0x38 && lopc <= 0x3f) {
				    // A conditional's static target is often the loop exit.
					// Prefer the successor this block exit took most recently
					// fall back to the static edge before linking.
				    for (int li = 0; li < CJitEngine::kLinkSlots; ++li)
				      if (cur->link[li].body) { spc = cur->link[li].tag; break; }
				    if (!spc) {
				      const int64_t disp = (int64_t)((uint64_t)(lop & 0x1FFFFF) << 43) >> 43;
				      spc = (((cur->tag & ~U64(1)) + 4 * (u64)(cur->prefix_len - 1)) + 4 + (u64)(disp * 4)) | (cur->tag & 1);
				    }
				  } else if (lopc == 0x30 || lopc == 0x34) {   // unconditional PC-relative target
				    const int64_t disp = (int64_t)((uint64_t)(lop & 0x1FFFFF) << 43) >> 43;
				    spc = (((cur->tag & ~U64(1)) + 4 * (u64)(cur->prefix_len - 1)) + 4 + (u64)(disp * 4)) | (cur->tag & 1);
				  } else if (TraceLinkFusion && lopc == 0x1a) {
				    for (int li = 0; li < CJitEngine::kLinkSlots; ++li)
				      if (cur->link[li].body) { spc = cur->link[li].tag; break; }
				    if (!spc || (spc & 1) != (cur->tag & 1)) break;   // no observed successor / mode change
				  } else break;                                       // breaker terminator: don't cross
				  if (!instruction_source_can_chain(spc)) break;
				  if (spc == b->tag) { closes = true; break; }   // back-edge to the head -> compile_trace closes the loop
				  CJitEngine::JitBlock* succ = m_jit->lookup(spc, start_asn, false);
				  if (!succ || succ == b || !succ->code || succ->prefix_len == 0) break;
				  if (!live_exec_matches(spc, succ->phys, succ->asm_global)) break;   // successor changed since compile -> don't fuse
				  bool dup = false; for (u32 j = 0; j < nb; ++j) if (blist[j] == succ) { dup = true; break; }
				  if (dup) break;
				  blist[nb++] = succ; cur = succ;
				}
				if (!TraceLoopsOnly || closes)
				{
					// Compilation can replace the trace that owns this pending exit cache.
					// Don't publish link with its previous source identity.
					m_link_from = nullptr;
					m_jit->compile_trace(m_jit->trace_slot(start_virt), blist, nb, sources, hs);
				}
			}
#endif   // JIT_TRACES
#ifdef JIT_VERIFY
			// Interpret the prefix (authoritative), recording each loaded value so the
			// compiled pass can replay it instead of re-reading memory. Skip the compare
			// if an interrupt/trap diverts us mid-prefix.
			u64 snap[64];   // Capture both integer register banks.
			memcpy(snap, state.r, sizeof(snap));
			u64 f_pre[64];  // FP file before the interp pass -- restored before the compiled pass below
			memcpy(f_pre, state.f, sizeof(f_pre));   // so the compiled FP ops read the same f[] the interp did
			m_verify_issue_base = state.instruction_count;
			m_verify_cc_control = UINT64_MAX; // Distinguish no write from any programmed CC_CTL value.
			const auto& verify = m_profile.cpu_state.verify;
			const size_t swap_bytes = m_profile.ipr_write.indexed ? sizeof(m_pal_temp_write) : 0;
			const int biu_index = verify.word_count + (int)(swap_bytes / sizeof(u64));
			const bool verify_indexed_iprs = m_profile.ipr_write.indexed != nullptr;
			const int cc_ctl_index = biu_index + (verify_indexed_iprs ? 19 : 0);
			const int ipr_count = cc_ctl_index + 1;
			auto cap_iprs = [&](u64* d) {
				d[cc_ctl_index] = m_verify_cc_control;
				if (verify.word_count) verify.capture(*this, d);
				if (swap_bytes) memcpy(d + verify.word_count, &m_pal_temp_write, swap_bytes);
				if (verify_indexed_iprs) {
					d[biu_index] = m_ev4_bcache.control;
					d[biu_index + 1] = m_ev4_dcache.control;
					d[biu_index + 2] = state.ibox_ctl;
					d[biu_index + 3] = state.slr;
					d[biu_index + 4] = state.pcr;
					d[biu_index + 5] = state.crr;
					d[biu_index + 6] = state.eien;
					d[biu_index + 7] = state.pcen;
					d[biu_index + 8] = state.slen;
					d[biu_index + 9] = state.cren;
					d[biu_index + 10] = state.sien;
					d[biu_index + 11] = state.asten;
					d[biu_index + 12] = state.aster;
					d[biu_index + 13] = state.sir;
					d[biu_index + 14] = state.astrr;
					d[biu_index + 15] = m_verify_tbia[TB_INDEX_ITB];
					d[biu_index + 16] = m_verify_tbia[TB_INDEX_DATA];
					d[biu_index + 17] = m_verify_icache_flush[0];
					d[biu_index + 18] = m_verify_icache_flush[1];
				}
			};
			auto put_iprs = [&](const u64* s, bool replay) {
				m_verify_cc_control = s[cc_ctl_index];
				if (verify.word_count)
					(replay ? verify.prepare_replay : verify.restore)(*this, s);
				if (swap_bytes) memcpy(&m_pal_temp_write, s + verify.word_count, swap_bytes);
				if (verify_indexed_iprs) {
					configure_ev4_bcache(s[biu_index]);
					configure_ev4_dcache(s[biu_index + 1], false);
					state.ibox_ctl = s[biu_index + 2];
					state.slr = static_cast<int>(s[biu_index + 3]);
					state.pcr = static_cast<int>(s[biu_index + 4]);
					state.crr = static_cast<int>(s[biu_index + 5]);
					state.eien = static_cast<int>(s[biu_index + 6]);
					state.pcen = static_cast<int>(s[biu_index + 7]);
					state.slen = static_cast<int>(s[biu_index + 8]);
					state.cren = static_cast<int>(s[biu_index + 9]);
					state.sien = static_cast<int>(s[biu_index + 10]);
					state.asten = static_cast<int>(s[biu_index + 11]);
					state.aster = static_cast<int>(s[biu_index + 12]);
					state.sir = static_cast<int>(s[biu_index + 13]);
					state.astrr = static_cast<int>(s[biu_index + 14]);
					m_verify_tbia[TB_INDEX_ITB] = s[biu_index + 15];
					m_verify_tbia[TB_INDEX_DATA] = s[biu_index + 16];
					m_verify_icache_flush[0] = s[biu_index + 17];
					m_verify_icache_flush[1] = s[biu_index + 18];
				}
				if (!replay) sync_register_bank();
			};
			auto ipr_ne = [&](int ii, u64 x, u64 y, bool side_exit = false) {
				return ii < verify.word_count ? verify.differs(ii, x, y, side_exit) : x != y;
			};
			// Capture family inputs before the authoritative interpreter pass.
			std::vector<u64> ipr_pre(ipr_count);
			cap_iprs(ipr_pre.data());
			// Side-exit-shaped verify: snapshot the interp reference at EVERY fused-block boundary it 
			// crosses, so a compiled trace/region that legitimately exits early is compared AT ITS EXIT
			// instead of being flagged as mismatch. Today's verify traces have no interior gates, so the
			// early-exit compare is dormant scaffolding the region will light up.
			u32 n_bnd = 0;
			u32 bnd_cnt[CJitEngine::kMaxTraceSegs];       // cumulative interp instr count at boundary
			u32 bnd_vn[CJitEngine::kMaxTraceSegs];        // interp load-log cursor at boundary
			u32 bnd_sn[CJitEngine::kMaxTraceSegs];        // interp store-log cursor at boundary
			u64 bnd_pc[CJitEngine::kMaxTraceSegs];        // interp pc at boundary (the resume PC)
			u64 bnd_r[CJitEngine::kMaxTraceSegs][64];     // Both integer register banks
			u64 bnd_f[CJitEngine::kMaxTraceSegs][64];     // FP file
			std::vector<u64> bnd_ipr((size_t)CJitEngine::kMaxTraceSegs * ipr_count);   // cap_iprs set
			u32 source_words[16] = {};   // observed backing words, copied before execution
			u32 verify_words[16] = {};   // actual reference instructions for mismatch diagnostics
			u32 vn = 0;   // loads recorded for replay
			u32 sn = 0;   // stores recorded for the compiled-pass compare
			u64 vpc = start_virt;
			u32 cur_len = b->prefix_len;   // current interpreted block's length + start tag; step 3
			u64 cur_tag = b->tag;          // advances these per segment across a fused trace
			u64 cur_source = b->phys;
			bool cur_asm = b->asm_global;
				u32 n_interp = 0;              // ops the interp ran over the trace's fused span (vs t->code's done)
			bool clean = true;
			CJitEngine::TraceFragment* vtr = m_jit->traces_enabled() ? m_jit->trace_lookup(start_virt, start_asn) : nullptr;
				if (vtr && (!m_jit->trace_ok(vtr, start_phys, sources) || !trace_segs_live(vtr))) vtr = nullptr;   // stale -> verify as a plain block
				const u32 nseg = vtr ? vtr->n_segs : 1;   // interp the trace's full fused span; else just block b
				for (u32 seg = 0; seg < nseg && clean; ++seg) {
				if (vtr) { cur_len = vtr->segs[seg].n_instr; cur_tag = vtr->segs[seg].guest_pc;
				           cur_source = vtr->segs[seg].phys_pc; cur_asm = vtr->segs[seg].asm_global; vpc = cur_tag; }
				for (u32 k = 0; k < cur_len; ++k)
			{
				// Compute the load's effective address from the live registers BEFORE
				// executing it (Rb may be the load's own dest), to compare against the JIT.
				// SRM copies over this code while its original instructions remain in the
				// icache until IMB. Classify the word execute() will fetch, not the changed
				// DRAM word, or a cached HW_ST can disappear from the reference store log.
				// This is a read-only peek: a miss is still fetched/translated by execute().
				u32 ins;
				if (!sources.read_word(cur_tag, cur_source, cur_asm, k, ins))
				{
					// No reliable candidate to classify. Preserve interpreted progress,
					// including a first-step fetch fault, and skip this comparison.
					execute();
					--budget;
					clean = false;
					break;
				}
				if (n_interp + k < 16) source_words[n_interp + k] = ins;
				peek_cached_instruction(&ins);
				if (n_interp + k < 16) verify_words[n_interp + k] = ins;
				const u32 opc = ins >> 26;
				// Compare retired or faulting state without replay effects.
				const bool executes = !m_profile.retires_instruction_at_decode(ins)
					&& !m_profile.requires_fen_at_decode(ins)
					&& !m_profile.requires_fen_for_fpcr(ins, state.fpcr);
				const int lra = (ins >> 21) & 0x1F;
				// Log the translation VA for virtual HW_LD and the helper's input PA for physical HW_LD.
				const auto hw_load = (executes && opc == 0x1b)
					? alpha_decode_hw_load(m_profile.hw_load, ins) : AlphaHWLoadDescriptor{};
				const bool is_hwld = (opc == 0x1b) && alpha_hw_load_compilable(hw_load);
				// RPCC/RC/RS (MISC 0x18) and family-marked IPRs read CPU state the verify can't
				// re-derive; the compiled forms pull their value from this same load log (jit_misc /
				// jit_hw_mfpr replay it), so log them like loads.
				const u32  miscfn = (ins & 0xFFFF);
				// Compiled misc reads: RC/RS (0xE000/0xF000) for all Ra incl. 31 (the flag-only side-effect
				// forms compile too); RPCC (0xC000) only when it has a GPR dest (Ra!=31).
				const bool is_miscrd = (opc == 0x18) && (miscfn == 0xE000 || miscfn == 0xF000 || (miscfn == 0xC000 && lra != 31));
				const auto ipr_read = (executes && opc == 0x19)
					? m_profile.ipr_read.describe(ins, (state.pc & 1) != 0) : AlphaIPRReadDescriptor{};
				const bool is_ipr_replay = (opc == 0x19)
					&& ipr_read.kind != AlphaIPRReadKind::Noop && ipr_read.replay
					&& (lra != 31 || !ipr_read.discard_safe);
				const bool is_fpld = (opc == 0x22 || opc == 0x23 || opc == 0x20 || opc == 0x21);   // LDS/LDT/LDF/LDG: dest is f[lra]
				// A discarded virtual HW_LD can still update model state on the memory access.
				const bool isld = executes && (((opc == 0x28 || opc == 0x29 || opc == 0x0a || opc == 0x0c
					|| opc == 0x2a || opc == 0x2b || opc == 0x0b || is_hwld || is_fpld) && lra != 31)
					|| (verify.capture_memory && is_hwld && hw_load.address == AlphaHWLoadAddress::Virtual)
					|| is_miscrd || is_ipr_replay);  // +LDBU/LDWU +LDx_L +LDQ_U +RPCC/RC/RS +ISUM +LDS/LDT
				u64 eva = 0;
				if (isld && !is_miscrd && !is_ipr_replay)   // misc/ISUM reads have no effective address -- only a logged value
				{
					const int lrb = (ins >> 16) & 0x1F;
					const int ldisp = is_hwld ? hw_load.displacement
						: (int)(int16_t)(ins & 0xFFFF);        // LDx:   16-bit
					eva = (lrb == 31 ? (u64)0 : state.r[RREG(lrb)]) + (u64)ldisp;
					if (is_hwld && hw_load.address == AlphaHWLoadAddress::Virtual)
						eva = alpha_hw_load_translation_address(hw_load, eva);
					if (opc == 0x0b) eva &= ~U64(7);   // LDQ_U: address forced to 8-byte alignment
				}
				// Stores touch memory, not GPRs, so record (addr,value) for the compiled-pass
				// compare. Ra (lra) is the value source; Rb is the base. Hardware stores
				// use the family-selected compiled forms and original physical address.
				const bool is_sc = (opc == 0x2e || opc == 0x2f);   // STL_C/STQ_C: store-conditional (success in Ra)
				const auto hw_store = (executes && opc == 0x1f)
					? alpha_decode_hw_store(m_profile.hw_store, ins) : AlphaHWStoreDescriptor{};
				const bool is_hwst = (opc == 0x1f) && alpha_hw_store_compilable(hw_store);
				const bool is_fpst = (opc == 0x26 || opc == 0x27 || opc == 0x24 || opc == 0x25);   // STS/STT/STF/STG: value source is f[lra]
				const bool isst = executes && (opc == 0x2c || opc == 0x2d || opc == 0x0d || opc == 0x0e || opc == 0x0f || is_sc || is_hwst || is_fpst);  // +STx_C +STQ_U +STS/STT
				u64 sva = 0, sval = 0;
				if (isst)
				{
					const int srb = (ins >> 16) & 0x1F;
					const int sdisp = is_hwst ? hw_store.displacement
						: (int)(int16_t)(ins & 0xFFFF);        // STx:   16-bit
					sva = (srb == 31 ? (u64)0 : state.r[RREG(srb)]) + (u64)sdisp;
					if (opc == 0x0f) sva &= ~U64(7);   // STQ_U: address forced to 8-byte alignment
					if (is_fpst) sval = (opc == 0x27) ? state.f[lra] : (opc == 0x26) ? (u64)ieee_sts(state.f[lra])
						: (opc == 0x24) ? (u64)vax_stf(state.f[lra]) : vax_stg(state.f[lra]);   // STT/STS/STF/STG
					else         sval = (lra == 31 ? (u64)0 : state.r[RREG(lra)]);
				}
				// Capture the computed target before execute() can change its source state.
				u64 jtgt = 0;
				bool jtgt_valid = false;
				if (executes && (opc == 0x1a || opc == 0x1e))
				{
					const int jrb = (ins >> 16) & 0x1F;
					const u64 source = jrb == 31 ? (u64)0 : state.r[RREG(jrb)];
					if (opc == 0x1e)
					{
						const auto entry = alpha_pal_return_descriptor(m_profile.pal, ins);
						jtgt = alpha_pal_return_target(entry, source, state.exc_addr);
						jtgt_valid = alpha_pal_return_valid(entry);
					}
					else
					{
						jtgt = (source & ~U64(3)) | (cur_tag & 3);
						jtgt_valid = true;
					}
				}
				const auto capture_memory = (isst || (isld && !is_miscrd && !is_ipr_replay)) ? verify.capture_memory : nullptr;
				const u32 old_memory_state = capture_memory ? capture_memory(*this) : AlphaJitVerifyPolicy::no_memory_change;
				execute();
				--budget;
				vpc += 4;
				if (state.pc != vpc) {
					// The terminator (a compiled branch at the last index) diverges to its
					// target -- expected. But execute() services an async interrupt/trap at the
					// TOP, before the instruction runs, so the interpreter can divert to a PAL
					// handler at the terminator WITHOUT executing the branch. Accept the
					// divergence only when state.pc is the branch's actual target; otherwise it's
					// an interrupt/trap and the compiled block (which doesn't model interrupts --
					// the dispatcher's !check_int guard handles that) legitimately differs, so
					// skip the compare instead of flagging a false mismatch.
					bool ok_branch = false;
					if (executes && k == cur_len - 1 &&
						(opc == 0x30 || opc == 0x34 || (opc >= 0x38 && opc <= 0x3f)))
					{
						const int64_t bdisp = (int64_t)((uint64_t)(ins & 0x1FFFFF) << 43) >> 43;
						const u64 tgt = vpc + (u64)(bdisp * 4);   // vpc == branch_pc + 4 (fall-through)
						ok_branch = (state.pc == tgt);
					}
					else if (executes && k == cur_len - 1 && (opc == 0x1a || opc == 0x1e))
					{
						ok_branch = jtgt_valid && (state.pc == jtgt); // selected computed return/jump target
					}
					else if (executes && k == cur_len - 1 && opc == 0x00)
					{
						// CALL_PAL vectored to its PALcode entry (pal_base | offset); the kernel-mode
						// path never traps, but accept the OPCDEC vector too.
						const u32 func = ins & 0x1FFFFFFF;
						const u64 voff = m_profile.pal.call_pal_entry(func, vpc - 4, vpc).offset;
						ok_branch = (state.pc == (state.pal_base | voff)) || (state.pc == (state.pal_base | pal_exception_offset(AlphaPALException::OpcodeDecode) | U64(1)));
					}
					if (!ok_branch)
						clean = false;
					break;
				}
				const u32 new_memory_state = capture_memory ? capture_memory(*this) : old_memory_state;
				const u32 memory_change = old_memory_state != new_memory_state ? new_memory_state : AlphaJitVerifyPolicy::no_memory_change;
				if (isld && vn < kJitVlogCap)
				{
					if (verify.capture_memory) m_verify_load_state[vn] = memory_change;
					m_jit_vaddr[vn] = eva;
					m_jit_vlog[vn] = is_fpld ? state.f[lra] : state.r[RREG(lra)];   // FP dest -> f[]; shadow-aware GPR otherwise
					vn++;
				}
				if (isst && sn < kJitVlogCap)
				{
					if (verify.capture_memory) m_verify_store_state[sn] = memory_change;
					m_jit_slog_addr[sn] = sva;
					m_jit_slog_val[sn] = sval;
					m_jit_slog_success[sn] = is_sc ? state.r[RREG(lra)] : (u64)1;   // STx_C result (post-execute); ordinary store = 1
					sn++;
				}
			}
			if (!clean) break;          // fault/divergence in this segment -> stop (compare skipped)
				n_interp += cur_len;        // this segment ran fully
				if (vtr && n_bnd < CJitEngine::kMaxTraceSegs) {
					// Side-exit-shaped verify: capture the reference AT this fused-block boundary.
					bnd_cnt[n_bnd] = n_interp; bnd_vn[n_bnd] = vn; bnd_sn[n_bnd] = sn; bnd_pc[n_bnd] = state.pc;
					memcpy(bnd_r[n_bnd], state.r, sizeof(bnd_r[0]));
					memcpy(bnd_f[n_bnd], state.f, sizeof(bnd_f[0]));
					if (ipr_count) cap_iprs(bnd_ipr.data() + (size_t)n_bnd * ipr_count);
					n_bnd++;
				}
				if (vtr && seg + 1 < nseg && state.pc != vtr->segs[seg + 1].guest_pc) break;   // path left the fused trace -> side-exit
				}   // end per-segment interp loop
				if (clean)
			{
				// (cap_iprs/put_iprs are defined above the interp reference pass -- the per-boundary
				// side-exit snapshots need them there.)
				std::vector<u64> ipr_interp(ipr_count);
				cap_iprs(ipr_interp.data());
				// FP file: compiled ITOFx writes state.f live (like the IPR writes); snapshot the
				// interp pass's result, compare after the compiled pass, then restore.
				u64 f_interp[64];
				memcpy(f_interp, state.f, sizeof(f_interp));
				u64 jr[64];   // Replay uses its own copy of both banks.
				memcpy(jr, snap, sizeof(jr));
				memcpy(state.f, f_pre, sizeof(f_pre));   // restore the FP file like the GPRs: the compiled pass reads pre-interp f
				put_iprs(ipr_pre.data(), true);
				const u64 interp_pc = state.pc;   // interpreter is authoritative for the PC
					const u32 n_stores_interp = sn;   // interp's RECORDED store count (sn), NOT the replay cursor m_jit_slog_i; a compiled pass must consume exactly this many (catches a missing/extra store)
				m_jit_vreplay = true;
				m_jit_vmismatch = false;
				m_jit_vlog_i = 0;
				m_jit_vlog_n = vn;
				m_jit_slog_i = 0;
				m_jit_slog_n = sn;
				sync_native_context();
				const auto replay_access = m_profile.mmu_address.access(*this, ACCESS_EXEC);
				m_jit->authorize_native(b, (uint32_t)replay_access.mode); // replay uses the restored mode
				const u32 done = m_jit->run_block(this, jr, b);   // also writes state.pc (the JIT's next PC)
				m_jit_vreplay = false;
				if (!vtr && done == b->prefix_len)
				{
					if (state.pc != interp_pc) {
						m_jit_vmismatch = true;
						// Compare the observed source with the words classified for the
						// reference pass, including any family-provided cached overrides.
						printf("[JIT][VERIFY] PC MISMATCH at %016llx: interp=%016llx jit=%016llx plen=%u\n",
							(unsigned long long) start_virt, (unsigned long long) interp_pc,
							(unsigned long long) state.pc, b->prefix_len);
						printf("   source:");
						for (u32 w = 0; w < b->prefix_len && w < 16; ++w) printf(" %08x", source_words[w]);
						printf("\n   reference:");
						for (u32 w = 0; w < b->prefix_len && w < 16; ++w)
							printf(" %08x", verify_words[w]);
						printf("\n   r1 i=%016llx j=%016llx  r2 i=%016llx j=%016llx  r5 snap=%016llx\n",
							(unsigned long long) state.r[1], (unsigned long long) jr[1],
							(unsigned long long) state.r[2], (unsigned long long) jr[2],
							(unsigned long long) snap[5]);
					}
					std::vector<u64> ipr_jit(ipr_count);
					cap_iprs(ipr_jit.data());   // compiled pass wrote IPRs into live state; check vs interp
					for (int ii = 0; ii < ipr_count; ii++) if (ipr_ne(ii, ipr_jit[ii], ipr_interp[ii]))
					{
						m_jit_vmismatch = true;
						printf("[JIT][VERIFY] IPR MISMATCH at %016llx slot %d: interp=%016llx jit=%016llx\n",
							(unsigned long long) start_virt, ii,
							(unsigned long long) ipr_interp[ii], (unsigned long long) ipr_jit[ii]);
					}
					for (int fi = 0; fi < 64; fi++) if (state.f[fi] != f_interp[fi])
					{
						m_jit_vmismatch = true;
						printf("[JIT][VERIFY] FP MISMATCH at %016llx f%d: interp=%016llx jit=%016llx\n",
							(unsigned long long) start_virt, fi,
							(unsigned long long) f_interp[fi], (unsigned long long) state.f[fi]);
					}
					if (m_jit_vlog_i != vn) {
						m_jit_vmismatch = true;
						printf("[JIT][VERIFY] LOAD COUNT MISMATCH at %016llx: interp=%u jit=%u\n", (unsigned long long) start_virt, vn, m_jit_vlog_i);
					}
					if (m_jit_slog_i != n_stores_interp) {
						m_jit_vmismatch = true;
						printf("[JIT][VERIFY] STORE COUNT MISMATCH at %016llx: interp=%u jit=%u\n", (unsigned long long) start_virt, n_stores_interp, m_jit_slog_i);
					}
						cc_last_sync += std::chrono::nanoseconds(m_jit->verify_compare(start_virt, state.r, jr, verify_words, b->prefix_len, m_jit_vmismatch) + g_diag_excluded_ns);   // don't bill the verify progress-print OR the PCI decode-off diag stall to the RPCC
						g_diag_excluded_ns = 0;   // consumed here in the verify path so jit_run's later sync doesn't double-count it
				}
				else if (m_jit_vmismatch)
				{
					// A deferred op (or a longer trace reference) prevents a GPR compare,
					// but any earlier replay mismatch still belongs to this compiled pass.
					cc_last_sync += std::chrono::nanoseconds(m_jit->verify_failed());
				}
				// verify extension: the production trace-run hook is gated off under JIT_VERIFY, so
				// exercise the trace HERE; re-restore pre-interp state, run t->code on a 2nd scratch
				// (replaying the same logged loads), then compare to the authoritative interp. This makes
				// the trace's own state.pc write + frame visible to the differential harness.
				if (m_jit->traces_enabled()) {
					CJitEngine::TraceFragment* tr = m_jit->trace_lookup(start_virt, start_asn);
					if (tr && m_jit->trace_ok(tr, start_phys, sources)
							&& trace_segs_live(tr)) {
						memcpy(state.f, f_pre, sizeof(f_pre));
						put_iprs(ipr_pre.data(), true); // Replay the trace from the same inputs as the block.
						u64 jr_t[64];
						memcpy(jr_t, snap, sizeof(jr_t));
						m_jit_vreplay = true; m_jit_vmismatch = false; m_jit_vlog_i = 0; m_jit_slog_i = 0;
						m_jit_vlog_n = vn; m_jit_slog_n = sn;
						sync_native_context();
						const u32 done_t = ((CJitEngine::JitFn)tr->code)(this, jr_t);
						m_jit_vreplay = false;
							if (done_t == n_interp) {
							if (state.pc != interp_pc)
							{
								m_jit_vmismatch = true;
								printf("[JIT][VERIFY] TRACE PC MISMATCH at %016llx: interp=%016llx trace=%016llx (n=%u)\n",
									(unsigned long long) start_virt, (unsigned long long) interp_pc,
									(unsigned long long) state.pc, n_interp);
							}
							std::vector<u64> ipr_jit_t(ipr_count); cap_iprs(ipr_jit_t.data());   // trace wrote IPRs into live state; check vs interp (parity with the block path)
							for (int ii = 0; ii < ipr_count; ii++) if (ipr_ne(ii, ipr_jit_t[ii], ipr_interp[ii])) {
								m_jit_vmismatch = true;
								printf("[JIT][VERIFY] TRACE IPR MISMATCH at %016llx slot %d: interp=%016llx trace=%016llx\n", (unsigned long long) start_virt, ii, (unsigned long long) ipr_interp[ii], (unsigned long long) ipr_jit_t[ii]);
							}
							for (int fi = 0; fi < 64; fi++) if (state.f[fi] != f_interp[fi]) {
								m_jit_vmismatch = true;
								printf("[JIT][VERIFY] TRACE FP MISMATCH at %016llx f%d: interp=%016llx trace=%016llx\n", (unsigned long long) start_virt, fi, (unsigned long long) f_interp[fi], (unsigned long long) state.f[fi]);
							}
							if (m_jit_vlog_i != vn) {
								m_jit_vmismatch = true;
								printf("[JIT][VERIFY] TRACE LOAD COUNT MISMATCH at %016llx: interp=%u trace=%u\n", (unsigned long long) start_virt, vn, m_jit_vlog_i);
							}
							if (m_jit_slog_i != n_stores_interp) {
								m_jit_vmismatch = true;
								printf("[JIT][VERIFY] TRACE STORE COUNT MISMATCH at %016llx: interp=%u trace=%u\n", (unsigned long long) start_virt, n_stores_interp, m_jit_slog_i);
							}
							cc_last_sync += std::chrono::nanoseconds(m_jit->verify_compare(start_virt, state.r, jr_t, verify_words, n_interp, m_jit_vmismatch));
							m_jit->note_trace_verify(0);   // full-span compare
						} else {
							// Early exit: legitimate if the trace stopped exactly at a fused-block
							// boundary the reference pass also crossed
							int bi = -1;
							for (u32 q = 0; q + 1 < n_bnd; ++q) if (bnd_cnt[q] == done_t) { bi = (int)q; break; }
							if (bi < 0) {
								// Mid-block early bail: a deferred op  stops compiled execution AT that op 
								// the BLOCK path silently skips its compare in exactly this case (done < prefix_len). 
								// Identify it by the bail PC: the fault/bail path wrote state.pc = the op's own 
								// address along the fused path. 
								u64 bail_pc = 0; u32 cum = 0;
								for (u32 s2 = 0; s2 < tr->n_segs; ++s2) {
									if (done_t < cum + tr->segs[s2].n_instr) { bail_pc = tr->segs[s2].guest_pc + 4 * (u64)(done_t - cum); break; }
									cum += tr->segs[s2].n_instr;
								}
								if (bail_pc && state.pc == bail_pc) {
									if (m_jit_vmismatch)
										cc_last_sync += std::chrono::nanoseconds(m_jit->verify_failed());
									m_jit->note_trace_verify(3);   // deferred-op bail: compare skipped (block-path parity)
								} else {
									m_jit_vmismatch = true;
									static int n_tcm = 0;   // rate-limited: a real count divergence repeats -- 25 samples suffice
									if (n_tcm++ < 25)
										printf("[JIT][VERIFY] TRACE COUNT MISMATCH at %016llx: interp_span=%u trace_done=%u pc=%016llx\n",
											(unsigned long long) start_virt, n_interp, done_t, (unsigned long long) state.pc);
									m_jit->note_trace_verify(2);   // true divergence: no boundary or bail-pc matches
									cc_last_sync += std::chrono::nanoseconds(m_jit->verify_failed());
								}
							} else {
								if (state.pc != bnd_pc[bi])
								{
									m_jit_vmismatch = true;
									printf("[JIT][VERIFY] TRACE SIDE-EXIT PC MISMATCH at %016llx: boundary=%016llx trace=%016llx (n=%u)\n",
										(unsigned long long) start_virt, (unsigned long long) bnd_pc[bi],
										(unsigned long long) state.pc, done_t);
								}
								std::vector<u64> ipr_jit_t(ipr_count); cap_iprs(ipr_jit_t.data());
								for (int ii = 0; ii < ipr_count; ii++)
									if (ipr_ne(ii, ipr_jit_t[ii], bnd_ipr[(size_t)bi * ipr_count + ii], true)) {
										m_jit_vmismatch = true;
										printf("[JIT][VERIFY] TRACE SIDE-EXIT IPR MISMATCH at %016llx slot %d: interp=%016llx trace=%016llx\n", (unsigned long long) start_virt, ii, (unsigned long long) bnd_ipr[(size_t)bi * ipr_count + ii], (unsigned long long) ipr_jit_t[ii]);
									}
								for (int fi = 0; fi < 64; fi++) if (state.f[fi] != bnd_f[bi][fi]) {
									m_jit_vmismatch = true;
									printf("[JIT][VERIFY] TRACE SIDE-EXIT FP MISMATCH at %016llx f%d: interp=%016llx trace=%016llx\n", (unsigned long long) start_virt, fi, (unsigned long long) bnd_f[bi][fi], (unsigned long long) state.f[fi]);
								}
								if (m_jit_vlog_i != bnd_vn[bi]) {
									m_jit_vmismatch = true;
									printf("[JIT][VERIFY] TRACE SIDE-EXIT LOAD COUNT MISMATCH at %016llx: interp=%u trace=%u\n", (unsigned long long) start_virt, bnd_vn[bi], m_jit_vlog_i);
								}
								if (m_jit_slog_i != bnd_sn[bi]) {
									m_jit_vmismatch = true;
									printf("[JIT][VERIFY] TRACE SIDE-EXIT STORE COUNT MISMATCH at %016llx: interp=%u trace=%u\n", (unsigned long long) start_virt, bnd_sn[bi], m_jit_slog_i);
								}
								cc_last_sync += std::chrono::nanoseconds(m_jit->verify_compare(start_virt, bnd_r[bi], jr_t, verify_words, done_t, m_jit_vmismatch));
								m_jit->note_trace_verify(1);   // legitimate boundary side-exit
							}
						}
					}
				}
				state.pc = interp_pc;   // restore; the block's PC write was only for the check
				put_iprs(ipr_interp.data(), false);   // roll back the compiled pass's live IPR writes (verify-only)
				memcpy(state.f, f_interp, sizeof(f_interp));   // ...and its FP writes
				instruction_fetch_event(AlphaInstructionFetchEvent::CompiledExit);     // compiled pass + raw pc restore bypassed set_pc
			}
			continue;
#else
			// A predecessor block's epilogue cache-missed and asked to be linked here. Now 
			// that we know this block is live and compiled (and its vgen was just refreshed above), 
			// snapshot it into the source's successor slots so its exit jumps straight in instead of 
			// returning.
			// 
			// Tag-keyed: an existing entry for this target MUST be refreshed in place.
			if (m_link_from) { m_jit->note_link_bail();
				if (instruction_source_can_chain(b->tag))
					m_jit->patch_edge(m_link_from, b->tag,
						b->vgen | (b->pal_shadow ? (U64(1) << 63) : 0), b->jit_body, b->asm_global,
						b->jit_body_same_page);
				m_link_from = nullptr; }
			m_jit_budget = budget;   // ceiling for compiled chains (epilogue stops at it)
#ifdef JIT_STATS
			const uint64_t _comp_t0 = jit_rdtsc();
#endif
			sync_native_context();
			const u32 done = m_jit->run_block(this, &state.r[0], b);
#ifdef JIT_STATS
			const uint64_t _comp_tsc = jit_rdtsc() - _comp_t0;   // host cycles in this compiled chain
#endif
			state.r[31] = 0;
			instruction_fetch_event(AlphaInstructionFetchEvent::CompiledExit);   // compiled block wrote pc natively (no set_pc); drop the stale cursor
			// state.pc is written by the compiled block itself (next PC, or the bail PC).
			// Account for the compiled ops: instruction count (+ cc_large for the legacy speed
			// calibration). state.cc (RPCC) is no longer advanced per-instruction.
			// wall-clock * cpu_hz at the jit_run boundary above, so a hot compiled loop can't
			// run the cycle counter ahead of real time
			state.instruction_count += done;
			cc_large += (u64)done * cc_per_instruction;
			budget -= done;
#ifdef JIT_STATS
			{
				const uint64_t _ns = m_jit->note_exec(done, 0, _comp_tsc, 0);
				cc_last_sync += std::chrono::nanoseconds(_ns);   // don't bill the stats-print stall to the wall-clock RPCC
				if (_ns)
				{
					printf("[JIT][STATS][CPU%d] int-kicks: eir %llu | sir %llu | ast %llu | irq_h %llu | timer %llu | delivered %llu | masked-at-poll %llu\n",
						(int)state.iProcNum, (unsigned long long)m_stat_kick[0], (unsigned long long)m_stat_kick[1], (unsigned long long)m_stat_kick[2],
						(unsigned long long)m_stat_kick[3], (unsigned long long)m_stat_kick[4], (unsigned long long)m_stat_kick[5], (unsigned long long)m_stat_kick[6]);
					memset(m_stat_kick, 0, sizeof(m_stat_kick));
					printf("[JIT][STATS][CPU%d] tb: dtbm-single %llu | double %llu | itb-miss %llu | dfault %llu | tbia %llu | tbiap %llu | tbis_d %llu | fills %llu | hint-invalid %llu | hint-other %llu\n",
						(int)state.iProcNum, (unsigned long long)m_stat_tb[0], (unsigned long long)m_stat_tb[1], (unsigned long long)m_stat_tb[2], (unsigned long long)m_stat_tb[3],
						(unsigned long long)m_stat_tb[4], (unsigned long long)m_stat_tb[5], (unsigned long long)m_stat_tb[6], (unsigned long long)m_stat_tb[7],
						(unsigned long long)m_stat_tb[8], (unsigned long long)m_stat_tb[9]);
					for (int k = 0; k < 6; k++)
					{
						int best = -1;
						for (int sl = 0; sl < 128; sl++) if (m_stat_va[sl][1] && (best < 0 || m_stat_va[sl][1] > m_stat_va[best][1])) best = sl;
						if (best < 0) break;
						printf("[JIT][STATS][CPU%d]   miss-page %016llx x%llu\n", (int)state.iProcNum, (unsigned long long)(m_stat_va[best][0] << 13), (unsigned long long)m_stat_va[best][1]);
						m_stat_va[best][1] = 0;
					}
					memset(m_stat_va, 0, sizeof(m_stat_va)); memset(m_stat_tb, 0, sizeof(m_stat_tb));
				}
#if defined(JIT_REGPROF) && defined(_WIN32)
				if (_ns && m_samples) jit_sampler_report();
#endif
			}
#endif
			if (done > 0) continue;   // progress made; done==0 (faulting first insn) falls through
#endif
		}

		// Miss path (cold): the up-front translation gave start_phys/start_asm (when have_phys).
		// We're not running a compiled block here, so drop any pending link request, interpret
		// the block, record it, and compile its prefix. Count the link-miss bail before dropping it.
		if (m_link_from) m_jit->note_link_bail();
		m_link_from = nullptr;
#ifdef JIT_STATS
		// Compiled with no code: the first op is a runtime breaker.
		if (have_phys && b && b->compiled && !b->code)
		{
			u32 breaker;
			if (sources.read_word(start_virt, start_phys, start_asm, 0, breaker))
				m_jit->note_interp_breaker(breaker);
		}
#endif
		u32 n = 0;
		u64 expected = start_virt;
#ifdef JIT_STATS
		const uint64_t _interp_t0 = jit_rdtsc();
#endif
		while (budget > 0)
		{
			execute();
			--budget;
			++n;
			expected += 4;
			if (state.pc != expected)
				break;
		}
#ifdef JIT_STATS
		cc_last_sync += std::chrono::nanoseconds(m_jit->note_exec(0, n, 0, jit_rdtsc() - _interp_t0));   // don't bill the stats-print stall to the wall-clock RPCC
#endif
		// Cached instructions may still differ from the legacy JIT's backing bytes.
		const bool src_stale = have_phys && !instruction_source_matches(start_virt, n);

		// Record only translatable block starts (a translation miss left have_phys false).
		if (have_phys && !src_stale && state.pc != expected)
		{
			CJitEngine::JitBlock* nb = m_jit->record(start_virt, start_phys, start_asn,
				start_pal_shadow, start_asm, n, sources);
			if (!nb->compiled)
				m_jit->compile_block(nb, sources,
					(void*)&CAlphaCPU::jit_read, (void*)&CAlphaCPU::jit_write,
					(void*)&CAlphaCPU::jit_opcdec, (void*)&CAlphaCPU::jit_hw_mfpr,
					(void*)&CAlphaCPU::jit_read_phys, (void*)&CAlphaCPU::jit_hw_mtpr,
					(void*)&CAlphaCPU::jit_write_phys, (void*)&CAlphaCPU::jit_indirect,
					(void*)&CAlphaCPU::jit_read_locked, (void*)&CAlphaCPU::jit_stc,
					(void*)&CAlphaCPU::jit_misc, (void*)&CAlphaCPU::jit_read_vpte, (void*)&CAlphaCPU::jit_read_wchk,
					(void*)&CAlphaCPU::jit_itof, (void*)&CAlphaCPU::jit_ftoi,
					(void*)&CAlphaCPU::jit_fltl,
					(void*)&CAlphaCPU::jit_fp_read, (void*)&CAlphaCPU::jit_fp_write,
					(void*)&CAlphaCPU::jit_fltv, (void*)&CAlphaCPU::jit_clear_lock);
		}
	}
}

// A diverging replay may issue more memory operations than the reference. Keep
// counting them, but never read stale or out-of-bounds log slots. The pass-level
// count comparison supplies the diagnostic and aggregates this failure once.
bool CAlphaCPU::jit_verify_load_slot(u32& slot)
{
	slot = m_jit_vlog_i++;
	if (slot < m_jit_vlog_n && slot < kJitVlogCap)
	{
#ifdef JIT_VERIFY
		const auto replay = m_profile.cpu_state.verify.replay_memory;
		if (replay && m_verify_load_state[slot] != AlphaJitVerifyPolicy::no_memory_change)
			replay(*this, m_verify_load_state[slot]);
#endif
		return true;
	}
	m_jit_vmismatch = true;
	return false;
}

bool CAlphaCPU::jit_verify_store_slot(u32& slot)
{
	slot = m_jit_slog_i++;
	if (slot < m_jit_slog_n && slot < kJitVlogCap)
	{
#ifdef JIT_VERIFY
		const auto replay = m_profile.cpu_state.verify.replay_memory;
		if (replay && m_verify_store_state[slot] != AlphaJitVerifyPolicy::no_memory_change)
			replay(*this, m_verify_store_state[slot]);
#endif
		return true;
	}
	m_jit_vmismatch = true;
	return false;
}

// The emitted slow path installs the faulting current_pc; its exit commits earlier
// guest registers before PAL dispatch. Match DATA_PHYS before any memory side effect.
int CAlphaCPU::jit_unalign(u64 va, u32 ins, int flags, int align)
{
	if (!ins || m_jit_vreplay) return 1;
	m_profile.data_fault.unaligned(*this, va, flags, ins, align);
	return 2;
}

// unaligned_fixup: perform a misaligned load/store in place. Every page the access touches is
// translated (and may fault) before any byte moves; MMIO bails to the interpreter.
int CAlphaCPU::jit_unaligned_rw(CAlphaCPU* cpu, u64 va, int size_bits, u32 ins, int rw, u64* data)
{
	if (!ins || cpu->m_jit_vreplay) return 1;
	const int n = size_bits / 8;
	const u64 va_last = va + n - 1;
	const int n1 = (int)(0x2000 - (va & U64(0x1FFF)));   // bytes on the first page
	u64 phys[2];
	const auto access = cpu->m_profile.mmu_address.access(*cpu, rw ? ACCESS_WRITE : ACCESS_READ);
	for (int k = 0; k < 2; ++k)
	{
		const u64 a = k ? va_last : va;
		if (k && ((va ^ va_last) >> 13) == 0) { phys[1] = phys[0] + n - 1; break; }
		const u64 vp = a & ~U64(0x1FFF);
		SDataPageCache& dpc = cpu->dpc_slot(rw, a, access.mode);
		if ((dpc.virt_page & ~(rw ? kDpcLLWatchTag : 0)) == vp
			&& dpc.valid && dpc.cm == access.mode && dpc.asn == access.asn)
			phys[k] = dpc.phys_base | (a & U64(0x1FFF));
		else
		{
			if (cpu->virt2phys(a, &phys[k], rw ? ACCESS_WRITE : ACCESS_READ, nullptr, ins)) return 2;
			dpc.phys_base = phys[k] & ~U64(0x1FFF);
			dpc.host_bias = ((phys[k] | U64(0x1FFF)) < cpu->direct_ram_size)
				? ((u64)cpu->dram_ptr + (phys[k] & ~U64(0x1FFF)) - vp) : 0;
			dpc.virt_page = dpc.host_bias
				? (rw ? cpu->write_dpc_tag(vp, phys[k]) : vp) : ~U64(0);
			dpc.cm = (u8)access.mode;
			dpc.asn = (u8)access.asn;
			dpc.valid = dpc.host_bias != 0;
		}
	}
	if (!cpu->is_ram(phys[0]) || !cpu->is_ram(phys[1])) return 1;   // MMIO: interpreter
	u64 v = rw ? *data : 0;
	for (int k = 0; k < n; ++k)
	{
		const u64 pa = (k < n1) ? phys[0] + k : phys[1] - (n - 1 - k);
		if (rw) cpu->write_physical(pa, 8, (u8)(v >> (k * 8)));
		else    v |= cpu->read_physical(pa, 8) << (k * 8);
	}
	if (!rw) *data = v;
	return 0;
}

static int jit_translate_memop(CAlphaCPU& cpu, u64 va, u64& phys, int flags, u32 ins)
{
	const u32 opcode = I_GETOP(ins);
	// Retry an EV4 LDQ_U/STQ_U fault with live Rb so VA retains bits 2:0 (21064 HRM §5.3.5).
	const bool retry_fault = cpu.get_profile().data_fault.unmasked_quad_va && (opcode == 0x0b || opcode == 0x0f);
	if (retry_fault) flags |= FAKE | DTB_REFERENCE;
	if (cpu.virt2phys(va, &phys, flags, nullptr, ins)) return retry_fault ? 1 : 2;
	return 0;
}

// JIT load helper (static). descr[7:0] is size_bits; production loads also carry the instruction in descr[63:32].
// Alignment/translation faults enter PAL directly unless the interpreter needs the original effective VA.
int CAlphaCPU::jit_read(CAlphaCPU* cpu, u64 va, u64 descr, u64* out)
{
	const int size_bits = (int)(descr & 0xff);
	const u32 ins = (u32)(descr >> 32);
	const u64 amask = (u64)(size_bits / 8) - 1;
	if (va & amask)
		return cpu->m_unaligned_fixup ? jit_unaligned_rw(cpu, va, size_bits, ins, 0, out)
		                              : cpu->jit_unalign(va, ins, ACCESS_READ, (int)amask);

	u64 phys;
	const auto access = cpu->m_profile.mmu_address.access(*cpu, ACCESS_READ);
	const u64 vp = va & ~U64(0x1FFF);
	SDataPageCache& dpc = cpu->dpc_slot(0, va, access.mode);
	if (dpc.virt_page == vp && dpc.valid && dpc.cm == access.mode && dpc.asn == access.asn)
	{
		phys = dpc.phys_base | (va & U64(0x1FFF));
	}
	else
	{
#if defined(JIT_REGPROF) && defined(_WIN32)
		cpu->m_dpc_miss[dpc.virt_page == ~U64(0) ? 0 : dpc.virt_page != vp ? 1 : 2]++;
#endif
		if (ins && !cpu->m_jit_vreplay)
		{
			// The emitted cold stub installed state.current_pc for native PAL or interpreter retry.
			const int result = jit_translate_memop(*cpu, va, phys, ACCESS_READ, ins);
			if (result) return result;
		}
		else if (cpu->virt2phys(va, &phys, ACCESS_READ | FAKE | DTB_REFERENCE, nullptr, ins)) return 1;
		dpc.phys_base = phys & ~U64(0x1FFF);
		dpc.host_bias = ((phys | U64(0x1FFF)) < cpu->direct_ram_size)
			? ((u64)cpu->dram_ptr + (phys & ~U64(0x1FFF)) - vp) : 0;
		dpc.virt_page = dpc.host_bias ? vp : ~U64(0);
		dpc.cm = (u8)access.mode;
		dpc.asn = (u8)access.asn;
		dpc.valid = dpc.host_bias != 0;
	}

	// DRAM only: bail on MMIO so the interpreter does device reads (side effects + ordering). This
	// MUST precede the verify replay: production bails here, and a device byte/word read is NOT
	// size-truncated (LDBU/LDWU use READ_VIRT, no sext func), so replaying an MMIO value and then
	// re-truncating it with movzx would falsely mismatch the interpreter. Bailing -> the compiled
	// block stops at the load (done < prefix_len) and the verify skips the compare, matching prod.
	if (!cpu->is_ram(phys))
		return 1;

	// Verify replay: return the value the interpreter pass loaded here, rather than
	// re-reading (another CPU may have written it)
	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_load_slot(i)) { *out = 0; return 0; }
		if (va != cpu->m_jit_vaddr[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] LOAD ADDR MISMATCH: compiled va=%016llx interp va=%016llx\n",
					(unsigned long long) va, (unsigned long long) cpu->m_jit_vaddr[i]);
		}
		*out = cpu->m_jit_vlog[i];
		return 0;
	}

	*out = cpu->read_physical(phys, size_bits);
	return 0;
}

// JIT FP load helper (static). descr packs size[7:0], format[17:16], instruction[63:32].
// FPSTART (FP disabled -> FEN bail; family summary rule) precedes the discarded-f31 and alignment checks.
// Production reuses jit_read's cache read/direct PAL faults; verify replays the interp's CONVERTED
// f-value (FP loads join the load log), so it consumes m_jit_vlog like an integer load.
int CAlphaCPU::jit_fp_read(CAlphaCPU* cpu, u64 va, u32 fa, u64 descr)
{
	if (!cpu->fp_start()) return 1;          // FEN trap (FPSTART)
	if (fa == 31) return 0;                    // f31 dest: interp skips the read
	const u64 amask = ((descr & 0xff) / 8) - 1;
	if ((va & amask) && !cpu->m_unaligned_fixup)   // fixup: jit_read below splits the access
		return cpu->jit_unalign(va, (u32)(descr >> 32), ACCESS_READ, (int)amask);
	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_load_slot(i)) { cpu->state.f[fa] = 0; return 0; }
		if (va != cpu->m_jit_vaddr[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] FP LOAD ADDR MISMATCH: compiled va=%016llx interp va=%016llx\n",
					(unsigned long long) va, (unsigned long long) cpu->m_jit_vaddr[i]);
		}
		cpu->state.f[fa] = cpu->m_jit_vlog[i];   // logged converted value (no re-convert)
		return 0;
	}
	u64 raw;
	const int result = jit_read(cpu, va, descr, &raw);
	if (result) return result;   // retain the distinction between retry and entered PAL
	switch ((descr >> 16) & 3)   // fmt: 0=T raw, 1=S ieee, 2=F vax, 3=G vax
	{
	case 1:  cpu->state.f[fa] = cpu->ieee_lds((u32)raw); break;   // LDS
	case 2:  cpu->state.f[fa] = cpu->vax_ldf((u32)raw); break;    // LDF
	case 3:  cpu->state.f[fa] = cpu->vax_ldg(raw);       break;    // LDG
	default: cpu->state.f[fa] = raw;                     break;    // LDT raw
	}
	return 0;
}

// JIT FP store helper (static). STS/STT: MEM[va] = convert(f[fa]) per DO_STS/DO_STT. Routes through
// jit_write so verify compares vs the store log (FP stores join it) and production writes.
int CAlphaCPU::jit_fp_write(CAlphaCPU* cpu, u64 va, u32 fa, u64 descr)
{
	if (!cpu->fp_start()) return 1;          // FEN trap (FPSTART)
	u64 value;
	switch ((descr >> 16) & 3)   // fmt: 0=T raw, 1=S ieee, 2=F vax, 3=G vax
	{
	case 1:  value = (u64)cpu->ieee_sts(cpu->state.f[fa]); break;   // STS
	case 2:  value = (u64)cpu->vax_stf(cpu->state.f[fa]); break;    // STF
	case 3:  value = cpu->vax_stg(cpu->state.f[fa]);       break;    // STG
	default: value = cpu->state.f[fa];                     break;    // STT raw
	}
	return jit_write(cpu, va, descr, value);
}

// JIT MISC read helper (static). RPCC (sel 0): the wall-clock-pinned cycle counter (DO_RPCC, JIT
// lane), synced to now at each read. RC (sel 1) / RS (sel 2): read the interrupt flag, then clear /
// set it. All three read state the differential verify can't re-derive (cc is time-varying; the
// flag is consumed by the read), so in verify we replay the interp pass's value -- like a load.
u64 CAlphaCPU::jit_misc(CAlphaCPU* cpu, u32 sel)
{
	if (cpu->m_jit_vreplay)
	{
		u32 i;
		return cpu->jit_verify_load_slot(i) ? cpu->m_jit_vlog[i] : 0; // no double side effect
	}

	switch (sel)
	{
	case 0:                                            // RPCC: model-selected counter value
		return cpu->rpcc_read();                       // live read (NetBSD PCC timecounter) + collision progress
	case 1:                                            // RC: Ra = bIntrFlag; bIntrFlag = false
	{
		u64 v = cpu->state.bIntrFlag ? 1 : 0;
		cpu->state.bIntrFlag = false;
		return v;
	}
	default:                                           // RS (sel 2): Ra = bIntrFlag; bIntrFlag = true
	{
		u64 v = cpu->state.bIntrFlag ? 1 : 0;
		cpu->state.bIntrFlag = true;
		return v;
	}
	}
}

// JIT int->FP move helper (static). ITOFx: f[fc] = fmt(value). Mirrors DO_ITOFx incl. FPSTART
// (FP disabled -> return 1, the FEN-trap bail; family summary rule). fmt: 0=T raw, 1=S, 2=F.
int CAlphaCPU::jit_itof(CAlphaCPU* cpu, u32 fc, u64 value, u32 fmt)
{
	if (!cpu->fp_start()) return 1;          // FEN trap: the interpreter vectors it
	if (fmt == 1)      cpu->state.f[fc] = cpu->ieee_lds((u32)value);
	else if (fmt == 2) cpu->state.f[fc] = cpu->vax_ldf(SWAP_VAXF((u32)value));
	else               cpu->state.f[fc] = value;
	return 0;
}

// JIT FP->int move helper (static). FTOIx: *out = fmt(f[fa]). Same FPSTART bail. fmt: 0=T, 1=S.
int CAlphaCPU::jit_ftoi(CAlphaCPU* cpu, u32 fa, u32 fmt, u64* out)
{
	if (!cpu->fp_start()) return 1;          // FEN trap: the interpreter vectors it
	*out = (fmt == 1) ? sext_u64_32(cpu->ieee_sts(cpu->state.f[fa])) : cpu->state.f[fa];
	return 0;
}

// JIT FLTL non-arithmetic helper (static). FPCR moves, sign-copies, FP conditional moves and the
// CVTLQ/CVTQL bit rearrangements -- mirrored verbatim from cpu_fp_operate.h; classify only routes
// these funcs here (no FP math, no /V trap forms). Returns 1 = FEN-trap bail.
int CAlphaCPU::jit_fltl(CAlphaCPU* cpu, u32 ins)
{
	if (!cpu->fp_start()) return 1;          // FEN trap: the interpreter vectors it
	u64* f = cpu->state.f;
	const u32 fa = (ins >> 21) & 0x1f, fb = (ins >> 16) & 0x1f, fc = ins & 0x1f;
	switch ((ins >> 5) & 0x7ff)
	{
	case 0x010:                                                                  // CVTLQ
		f[fc] = sext_u64_32(((f[fb] >> 32) & 0xC0000000) | ((f[fb] >> 29) & 0x3FFFFFFF));
		break;
	case 0x020: f[fc] = (f[fa] & FPR_SIGN) | (f[fb] & ~FPR_SIGN); break;          // CPYS
	case 0x021: f[fc] = ((f[fa] & FPR_SIGN) ^ FPR_SIGN) | (f[fb] & ~FPR_SIGN); break;   // CPYSN
	case 0x022:                                                                  // CPYSE
		f[fc] = (f[fa] & (FPR_SIGN | FPR_EXP)) | (f[fb] & ~(FPR_SIGN | FPR_EXP));
		break;
	case 0x024: cpu->write_fpcr_arch(f[fa]); break;                               // MT_FPCR
	case 0x025: f[fa] = cpu->read_fpcr_arch(); break;                             // MF_FPCR (dest = Fa)
	case 0x02a: if ((f[fa] & ~FPR_SIGN) == 0) f[fc] = f[fb]; break;               // FCMOVEQ
	case 0x02b: if ((f[fa] & ~FPR_SIGN) != 0) f[fc] = f[fb]; break;               // FCMOVNE
	case 0x02c: if ((f[fa] & FPR_SIGN) && (f[fa] & ~FPR_SIGN) != 0) f[fc] = f[fb]; break;   // FCMOVLT
	case 0x02d: if (!(f[fa] & FPR_SIGN) || (f[fa] & ~FPR_SIGN) == 0) f[fc] = f[fb]; break;  // FCMOVGE
	case 0x02e: if ((f[fa] & FPR_SIGN) || (f[fa] & ~FPR_SIGN) == 0) f[fc] = f[fb]; break;   // FCMOVLE
	case 0x02f: if (!(f[fa] & FPR_SIGN) && (f[fa] & ~FPR_SIGN) != 0) f[fc] = f[fb]; break;  // FCMOVGT
	case 0x030: {                                                                // CVTQL (no /V form)
		u64 cvtql_src = f[fb];
		f[fc] = ((cvtql_src & U64(0xC0000000)) << 32) | ((cvtql_src & U64(0x3FFFFFFF)) << 29);
		if (FPR_GETSIGN(cvtql_src) ? (cvtql_src < U64(0xFFFFFFFF80000000)) :
			(cvtql_src > U64(0x000000007FFFFFFF)))
			cpu->record_cvtql_overflow();
		break;
	}
	}
	return 0;
}

// JIT VAX-FP arithmetic helper (static). FLTV (0x15): mirrors the interpreter's vax_* dispatch into
// f[fc]. FPSTART bail (return 1) if FP disabled. Returns 2 when the op delivered an arith trap: vax_trap
// GO_PALs (sets state.pc + exc_sum) and marks the helper's trap flag; the caller honors state.pc -- the op
// runs exactly once (no re-execute). Returns 0 on the common no-trap path. Fc==31 is gated out in classify.
int CAlphaCPU::jit_fltv(CAlphaCPU* cpu, u32 ins)
{
	if (!cpu->fp_start()) return 1;          // FEN trap (FPSTART): op not run
	cpu->m_jit_fltv_trapped = false;
	u64* f = cpu->state.f;
	const u32 fa = (ins >> 21) & 0x1f, fb = (ins >> 16) & 0x1f, fc = ins & 0x1f;
	const u32 fn = (ins >> 5) & 0x7ff;
	UFP u;
	switch (fn)
	{
	case 0x0a5: case 0x4a5: f[fc] = (cpu->vax_fcmp(f[fa], f[fb], ins) == 0) ? U64(0x4000000000000000) : 0; break;   // CMPGEQ
	case 0x0a6: case 0x4a6: f[fc] = (cpu->vax_fcmp(f[fa], f[fb], ins) < 0) ? U64(0x4000000000000000) : 0; break;   // CMPGLT
	case 0x0a7: case 0x4a7: f[fc] = (cpu->vax_fcmp(f[fa], f[fb], ins) <= 0) ? U64(0x4000000000000000) : 0; break;   // CMPGLE
	case 0x03c: case 0x0bc: f[fc] = cpu->vax_cvtif(f[fb], ins, DT_F); break;   // CVTQF
	case 0x03e: case 0x0be: f[fc] = cpu->vax_cvtif(f[fb], ins, DT_G); break;   // CVTQG
	default:
		switch (fn & 0x7f)
		{
		case 0x000: f[fc] = cpu->vax_fadd(f[fa], f[fb], ins, DT_F, false); break;   // ADDF
		case 0x001: f[fc] = cpu->vax_fadd(f[fa], f[fb], ins, DT_F, true);  break;   // SUBF
		case 0x002: f[fc] = cpu->vax_fmul(f[fa], f[fb], ins, DT_F);        break;   // MULF
		case 0x003: f[fc] = cpu->vax_fdiv(f[fa], f[fb], ins, DT_F);        break;   // DIVF
		case 0x01e: cpu->vax_unpack_d(f[fb], &u, ins); f[fc] = cpu->vax_rpack(&u, ins, DT_G); break;   // CVTDG
		case 0x020: f[fc] = cpu->vax_fadd(f[fa], f[fb], ins, DT_G, false); break;   // ADDG
		case 0x021: f[fc] = cpu->vax_fadd(f[fa], f[fb], ins, DT_G, true);  break;   // SUBG
		case 0x022: f[fc] = cpu->vax_fmul(f[fa], f[fb], ins, DT_G);        break;   // MULG
		case 0x023: f[fc] = cpu->vax_fdiv(f[fa], f[fb], ins, DT_G);        break;   // DIVG
		case 0x02c: cpu->vax_unpack(f[fb], &u, ins); f[fc] = cpu->vax_rpack(&u, ins, DT_F); break;   // CVTGF
		case 0x02d: cpu->vax_unpack(f[fb], &u, ins); f[fc] = cpu->vax_rpack_d(&u, ins);     break;   // CVTGD
		case 0x02f: f[fc] = cpu->vax_cvtfi(f[fb], ins); break;   // CVTGQ
		}
	}
	return cpu->m_jit_fltv_trapped ? 2 : 0;   // vax_trap GO_PAL'd -> caller honors state.pc
}

// JIT load-locked helper (static). LDx_L: the verify-checked load PLUS cpu_lock -- the EV68 LL/SC
// exclusive monitor. cpu_lock establishes the per-CPU RAM reservation atomically with the load.
// Jensen sets its board lock flag on a cacheable LDx_L (PB22H-KB, Table 15-1).
int CAlphaCPU::jit_read_locked(CAlphaCPU* cpu, u64 va, u64 descr, u64* out)
{
	const int size_bits = (int)(descr & 0xff);
	const u32 ins = (u32)(descr >> 32);
	const u64 amask = (u64)(size_bits / 8) - 1;
	if (va & amask) return cpu->jit_unalign(va, ins, ACCESS_READ, (int)amask);

	u64 phys;
	const auto access = cpu->m_profile.mmu_address.access(*cpu, ACCESS_READ);
	const u64 vp = va & ~U64(0x1FFF);
	SDataPageCache& dpc = cpu->dpc_slot(0, va, access.mode);
	if (dpc.virt_page == vp && dpc.valid && dpc.cm == access.mode && dpc.asn == access.asn)
	{
		phys = dpc.phys_base | (va & U64(0x1FFF));
	}
	else
	{
#if defined(JIT_REGPROF) && defined(_WIN32)
		cpu->m_dpc_miss[dpc.virt_page == ~U64(0) ? 0 : dpc.virt_page != vp ? 1 : 2]++;
#endif
		if (ins && !cpu->m_jit_vreplay)
		{
			// The emitter installed current_pc. Translation faults enter native PAL here.
			if (cpu->virt2phys(va, &phys, ACCESS_READ, nullptr, ins)) return 2;
		}
		else if (cpu->virt2phys(va, &phys, ACCESS_READ | FAKE | DTB_REFERENCE, nullptr, ins)) return 1;
		dpc.phys_base = phys & ~U64(0x1FFF);
		dpc.host_bias = ((phys | U64(0x1FFF)) < cpu->direct_ram_size)
			? ((u64)cpu->dram_ptr + (phys & ~U64(0x1FFF)) - vp) : 0;
		dpc.virt_page = dpc.host_bias ? vp : ~U64(0);
		dpc.cm = (u8)access.mode;
		dpc.asn = (u8)access.asn;
		dpc.valid = dpc.host_bias != 0;
	}

	if (!cpu->is_ram(phys))                    // MMIO: interpreter handles the I/O-space locked path
		return 1;

	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_load_slot(i)) { *out = 0; return 0; }
		if (va != cpu->m_jit_vaddr[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] LDx_L ADDR MISMATCH: compiled va=%016llx interp va=%016llx\n",
					(unsigned long long) va, (unsigned long long) cpu->m_jit_vaddr[i]);
		}
		*out = cpu->m_jit_vlog[i];   // the interp pass's (already sign-extended) value
		// The interpreter already established or consumed the real reservation.
		// Replaying a logged load must not publish a new one with a newer generation.
		return 0;
	}
	else
	{
		const u64 raw = cpu->read_locked_physical(phys, size_bits);
		*out = (size_bits == 32) ? sext_u64_32(raw) : raw;   // LDL_L sign-extends; LDQ_L is the full quad
	}
	return 0;
}

// Virtual HW_LD helper. "descr" carries the instruction, transfer size, access flags and VA alignment.
// normal build will deliver translation faults directly; verify retains a side-effect-free replay probe.
int CAlphaCPU::jit_read_vpte(CAlphaCPU* cpu, u64 va, u64 descr, u64* out)
{
	const int size_bits = (int)(descr & 0xff);
	const bool vpte = (descr & 0x100) != 0;
	const bool alt = (descr & 0x200) != 0;
	const bool wchk = (descr & 0x400) != 0;
	const u32 ins = (u32)(descr >> 32);
	const u64 amask = (u64)(size_bits / 8) - 1;
	if (descr & kAlphaHWLoadAlignBeforeTranslation)
		va &= ~amask;

	u64 phys;
	const int flags = ACCESS_READ | (vpte ? VPTE : 0) | (alt ? ALT : 0) | (wchk ? WRCHK : 0);
	if (ins && !cpu->m_jit_vreplay)
	{
		// The emitter installed current_pc. A nonzero result has already selected the
		// native-PAL DTB/access-fault entry.
		if (cpu->virt2phys(va, &phys, flags, nullptr, ins)) return 2;
	}
	else if (cpu->virt2phys(va, &phys, flags | FAKE | DTB_REFERENCE, nullptr, ins)) return 1;

	phys &= ~amask;

	if (!cpu->is_ram(phys))                   // MMIO: bail before the replay (mirrors jit_read)
		return 1;

	if (cpu->m_jit_vreplay)
	{
		if (((ins >> 21) & 0x1f) == 31 && !cpu->m_profile.cpu_state.verify.capture_memory)
		{
			*out = 0;
			return 0;
		}
		u32 i;
		if (!cpu->jit_verify_load_slot(i)) { *out = 0; return 0; }
		if (va != cpu->m_jit_vaddr[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] HW_LD VIRT ADDR MISMATCH: compiled va=%016llx interp va=%016llx\n",
					(unsigned long long) va, (unsigned long long) cpu->m_jit_vaddr[i]);
		}
		*out = cpu->m_jit_vlog[i];
		return 0;
	}

	*out = cpu->read_physical(phys, size_bits);
	return 0;
}

// JIT HW_LD WrChk helper (static). HW_LD func 0xa (DO_HW_LDL case 10, HRM TYPE 1012 WrChk): a
// longword VIRTUAL read that ALSO requires WRITE access -- the interpreter ACVs if read OR write
// protection is clear (virt2phys WRCHK) and faults FOR/FOW. Side-effect-free TB probe mirroring
// jit_read_vpte but checked vs CURRENT mode (not kernel); bails (interp re-runs + vectors the
// fault) on miss/protection/fault/MMIO. Verify replays the value like any load.
int CAlphaCPU::jit_read_wchk(CAlphaCPU* cpu, u64 va, int size_bits, u64* out)
{
	const u64 amask = (u64)(size_bits / 8) - 1;
	if (va & amask) return 1;                 // unaligned: let the interpreter handle it

	const auto access = cpu->m_profile.mmu_address.access(*cpu, ACCESS_READ | WRCHK);
	const int i = cpu->FindTBEntry(va, ACCESS_READ | WRCHK, access.asn);
	if (i < 0) return 1;                       // TB miss
	const auto& e = cpu->state.tb[TB_INDEX_DATA][i];
	const int cm = access.mode;
	if (!e.access[0][cm]) return 1;            // no read access (ACV)
	if (!e.access[1][cm]) return 1;            // no write access -- WrChk fails (ACV)
	if (e.fault[0] || e.fault[1]) return 1;    // FOR/FOW: bail so the interpreter vectors the fault
	const u64 phys = e.translated_address(va);

	if (!cpu->is_ram(phys))                   // MMIO: bail before the replay (mirrors jit_read_vpte)
		return 1;
	cpu->note_dtb_hit(i);

	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_load_slot(i)) { *out = 0; return 0; }
		if (va != cpu->m_jit_vaddr[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] WCHK ADDR MISMATCH: compiled va=%016llx interp va=%016llx\n",
					(unsigned long long) va, (unsigned long long) cpu->m_jit_vaddr[i]);
		}
		*out = cpu->m_jit_vlog[i];
		return 0;
	}

	*out = cpu->read_physical(phys, size_bits);
	return 0;
}

// JIT HW_LD helper (static). Physical read of size_bits at phys -> *out with NO translation -
// the PALmode HW_LD physical longword/quadword forms (func 0/1). Aligns like READ_PHYS_NT.
// Verify replays the interpreter's value (race-free); MMIO bails so the interpreter does the
// ordered device read. Returns 0 on success, 1 on a bail.
int CAlphaCPU::jit_read_phys(CAlphaCPU* cpu, u64 phys, int size_bits, u64* out)
{
	// MMIO: bail before the replay so verify models production (which bails here). A device read
	// isn't size-truncated, so a replayed+re-truncated value would falsely mismatch.
	if (!cpu->is_ram(phys))
		return 1;

	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_load_slot(i)) { *out = 0; return 0; }
		if (phys != cpu->m_jit_vaddr[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] HW_LD ADDR MISMATCH: compiled pa=%016llx interp pa=%016llx\n",
					(unsigned long long) phys, (unsigned long long) cpu->m_jit_vaddr[i]);
		}
		*out = cpu->m_jit_vlog[i];
		return 0;
	}

	phys &= ~((u64)(size_bits / 8) - 1);     // align like READ_PHYS_NT (ALIGN_PHYS)
	*out = cpu->read_physical(phys, size_bits);
	return 0;
}

// JIT store helper: the descriptor and three-way return contract match jit_read.
int CAlphaCPU::jit_write(CAlphaCPU* cpu, u64 va, u64 descr, u64 value)
{
	const int size_bits = (int)(descr & 0xff);
	const u32 ins = (u32)(descr >> 32);
	const u64 amask = (u64)(size_bits / 8) - 1;
	if (va & amask)
		return cpu->m_unaligned_fixup ? jit_unaligned_rw(cpu, va, size_bits, ins, 1, &value)
		                              : cpu->jit_unalign(va, ins, ACCESS_WRITE, (int)amask);

	// Verify: the interpreter pass already performed (and recorded) this store. Compare
	// rather than write -- stores change memory, not GPRs, so the differential GPR check
	// can't see them; this is how compiled stores get validated.
	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_store_slot(i)) return 0;
		if (va != cpu->m_jit_slog_addr[i] || value != cpu->m_jit_slog_val[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] STORE MISMATCH: compiled va=%016llx val=%016llx  interp va=%016llx val=%016llx\n",
					(unsigned long long) va, (unsigned long long) value,
					(unsigned long long) cpu->m_jit_slog_addr[i], (unsigned long long) cpu->m_jit_slog_val[i]);
		}
		return 0;
	}

	u64 phys;
	const auto access = cpu->m_profile.mmu_address.access(*cpu, ACCESS_WRITE);
	const u64 vp = va & ~U64(0x1FFF);
	SDataPageCache& dpc = cpu->dpc_slot(1, va, access.mode);
	if ((dpc.virt_page & ~kDpcLLWatchTag) == vp
		&& dpc.valid && dpc.cm == access.mode && dpc.asn == access.asn)
	{
		phys = dpc.phys_base | (va & U64(0x1FFF));
	}
	else
	{
#if defined(JIT_REGPROF) && defined(_WIN32)
		cpu->m_dpc_miss[dpc.virt_page == ~U64(0) ? 0 : (dpc.virt_page & ~kDpcLLWatchTag) != vp ? 1 : 2]++;
#endif
		if (ins && !cpu->m_jit_vreplay)
		{
			const int result = jit_translate_memop(*cpu, va, phys, ACCESS_WRITE, ins);
			if (result) return result;
		}
		else
		{
			const int i = cpu->FindTBEntry(va, ACCESS_WRITE, access.asn);
			if (i < 0) return 1;
			const auto& e = cpu->state.tb[TB_INDEX_DATA][i];
			if (!e.access[1][access.mode] || e.fault[1]) return 1;
			phys = e.translated_address(va);
			cpu->note_dtb_hit(i);
		}
		dpc.phys_base = phys & ~U64(0x1FFF);
		dpc.host_bias = ((phys | U64(0x1FFF)) < cpu->direct_ram_size)
			? ((u64)cpu->dram_ptr + (phys & ~U64(0x1FFF)) - vp) : 0;
		dpc.virt_page = dpc.host_bias ? cpu->write_dpc_tag(vp, phys) : ~U64(0);
		dpc.cm = (u8)access.mode;
		dpc.asn = (u8)access.asn;
		dpc.valid = dpc.host_bias != 0;
	}

	cpu->write_physical(phys, size_bits, value);
	return 0;
}

// JIT HW_ST helper (static). Physical write of size_bits = value at phys with NO translation -
// the PALmode HW_ST physical longword/quadword forms (func 0/1). Aligns like WRITE_PHYS_NT.
// Verify compares against the interpreter's recorded store (stores change memory, not GPRs);
// MMIO bails so the interpreter does the ordered device write. Returns 0 on success, 1 on a bail.
int CAlphaCPU::jit_write_phys(CAlphaCPU* cpu, u64 phys, int size_bits, u64 value)
{
	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_store_slot(i)) return 0;
		if (phys != cpu->m_jit_slog_addr[i] || value != cpu->m_jit_slog_val[i])
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] HW_ST STORE MISMATCH: compiled pa=%016llx val=%016llx  interp pa=%016llx val=%016llx\n",
					(unsigned long long) phys, (unsigned long long) value,
					(unsigned long long) cpu->m_jit_slog_addr[i], (unsigned long long) cpu->m_jit_slog_val[i]);
		}
		return 0;
	}

	phys &= ~((u64)(size_bits / 8) - 1);     // align like WRITE_PHYS_NT (ALIGN_PHYS)
	if (!cpu->is_ram(phys))
		return 1;                              // MMIO: let the interpreter do the ordered write
	cpu->write_physical(phys, size_bits, value);
	return 0;
}

// JIT store-conditional helper (static). On EV68, same-address STx_C uses the emulator's
// CAS-backed MP model; different-address same-line STx_C stores without comparing
// against the LDx_L datum.
// Jensen tests and clears its board lock flag on a cacheable STx_C (PB22H-KB, p. 3-2).
u64 CAlphaCPU::jit_stc(CAlphaCPU* cpu, u64 va, u64 descr, u64 value)
{
	const int size_bits = (int)(descr & 0xff);
	const u64 amask = (u64)(size_bits / 8) - 1;
	if (va & amask)
		return (u64)cpu->jit_unalign(va, (u32)(descr >> 32), ACCESS_WRITE, (int)amask) << 8;
	if (cpu->m_jit_vreplay)
	{
		u32 i;
		if (!cpu->jit_verify_store_slot(i)) return 0;
		const u64 success = cpu->m_jit_slog_success[i];
		if (va != cpu->m_jit_slog_addr[i] || (success && value != cpu->m_jit_slog_val[i]))
		{
			cpu->m_jit_vmismatch = true;
			static int n = 0;
			if (n++ < 50)
				printf("[JIT] STx_C MISMATCH: compiled va=%016llx val=%016llx ok=%llu  interp va=%016llx val=%016llx\n",
					(unsigned long long) va, (unsigned long long) value, (unsigned long long) success,
					(unsigned long long) cpu->m_jit_slog_addr[i], (unsigned long long) cpu->m_jit_slog_val[i]);
		}
		return success;
	}

	// Side-effect-free write-path translation (mirror jit_write); bail to the interpreter on a TB
	// miss / protection / fault-on-write so it does the side-effecting translation.
	u64 phys;
	const auto access = cpu->m_profile.mmu_address.access(*cpu, ACCESS_WRITE);
	const u64 vp = va & ~U64(0x1FFF);
	SDataPageCache& dpc = cpu->dpc_slot(1, va, access.mode);
	if ((dpc.virt_page & ~kDpcLLWatchTag) == vp
		&& dpc.valid && dpc.cm == access.mode && dpc.asn == access.asn)
	{
		phys = dpc.phys_base | (va & U64(0x1FFF));
	}
	else
	{
#if defined(JIT_REGPROF) && defined(_WIN32)
		cpu->m_dpc_miss[dpc.virt_page == ~U64(0) ? 0 : (dpc.virt_page & ~kDpcLLWatchTag) != vp ? 1 : 2]++;
#endif
		const auto address = cpu->m_profile.mmu_address.map(*cpu, va, ACCESS_WRITE, access.mode);
		if (address.kind == AlphaMMUAddressKind::Direct)
			phys = address.phys;                                             // KSEG: never in the TB
		else
		{
			if (address.kind != AlphaMMUAddressKind::TranslationBuffer) return U64(0x100);   // ACV
			const int i = cpu->FindTBEntry(va, ACCESS_WRITE, access.asn);
			if (i < 0) return U64(0x100);                                    // TB miss
			const auto& e = cpu->state.tb[TB_INDEX_DATA][i];
			if (!e.access[1][access.mode]) return U64(0x100);                 // protection (ACV)
			if (e.fault[1]) return U64(0x100);                               // fault-on-write (FOW)
			phys = e.translated_address(va);
			cpu->note_dtb_hit(i);
		}
		dpc.phys_base = phys & ~U64(0x1FFF);
		dpc.host_bias = ((phys | U64(0x1FFF)) < cpu->direct_ram_size)
			? ((u64)cpu->dram_ptr + (phys & ~U64(0x1FFF)) - vp) : 0;
		dpc.virt_page = dpc.host_bias ? cpu->write_dpc_tag(vp, phys) : ~U64(0);
		dpc.cm = (u8)access.mode;
		dpc.asn = (u8)access.asn;
		dpc.valid = dpc.host_bias != 0;
	}

	// Shared LL/SC path: consumes the monitor, applies the ABA sequence guard,
	// CASes RAM or performs the MMIO conditional store.
	return cpu->store_conditional_physical(phys, size_bits, value);
}

/* CALL_PAL OPCDEC trap: a privileged function (< 0x40) attempted in user mode. Mirrors
   GO_PAL(AlphaPALException::OpcodeDecode) -- save the faulting PC in EXC_ADDR, vector to the PALcode OPCDEC entry,
   and clear the load-lock flag */
void CAlphaCPU::jit_opcdec(CAlphaCPU* cpu, u64 cpc)
{
	cpu->enter_pal_exception(cpu->pal_exception_entry(AlphaPALException::OpcodeDecode, cpc));
}

/* HW_MFPR (PALmode): the family decodes the complete instruction. */
u64 CAlphaCPU::jit_hw_mfpr(CAlphaCPU* cpu, u32 ins, bool pal_mode)
{
	// Replay reads of asynchronous state from the interpreter reference pass.
	const auto descriptor = cpu->m_profile.ipr_read.describe(ins, pal_mode);
	if (cpu->m_jit_vreplay && descriptor.replay)
	{
		u32 i;
		return cpu->jit_verify_load_slot(i) ? cpu->m_jit_vlog[i] : 0;
	}
	return cpu->read_ipr(ins, descriptor, cpu->state.instruction_count);
}

// The family policy owns the write; its descriptor controls compiled eligibility.
void CAlphaCPU::jit_hw_mtpr(CAlphaCPU* cpu, u32 instruction, u64 value)
{
	cpu->write_ipr(instruction, value, AlphaIPRWriteContext::Compiled);
}

void CAlphaCPU::jit_clear_lock(CAlphaCPU* cpu)
{
	// Replay retains the interpreter's final reservation.
	if (!cpu->m_jit_vreplay)
		cpu->cSystem->cpu_clear_lock(cpu->state.iProcNum);
}

// JIT indirect-jump chaining helper (static). For a compiled JMP/HW_RET, look up the block at the
// runtime target in this CPU's block cache (the dispatcher's own lookup -- validates valid + tag +
// asn/asm_global) and return its chained re-entry point if it's compiled and runnable in the current
// context; else null, so the compiled jump bails to the dispatcher. Keying on the actual target lets
// any number of distinct targets chain without the old single-slot link thrashing on varying jumps.
void* CAlphaCPU::jit_indirect(CAlphaCPU* cpu, u64 target, void* link_cache)
{
#if defined(JIT_STATS) && defined(JIT_STATS_RESOLVER_TSC)   // two RDTSCs per call: perturbs throughput
	const uint64_t t0 = jit_rdtsc();
	void* const r = jit_indirect_impl(cpu, target, link_cache);
	cpu->m_jit->note_resolver_tsc(jit_rdtsc() - t0);
	return r;
#else
	return jit_indirect_impl(cpu, target, link_cache);
#endif
}

void* CAlphaCPU::jit_indirect_impl(CAlphaCPU* cpu, u64 target, void* link_cache)
{
	cpu->m_jit->note_jmp_attempt();
	// Family entry preparation must not be bypassed by an indirect chain.
	if (!cpu->instruction_source_can_chain(target))
		return nullptr;
	const auto access = cpu->m_profile.mmu_address.access(*cpu, ACCESS_EXEC);
	CJitEngine::JitBlock* b = cpu->m_jit->lookup(target, (u32)access.asn,
		(target & 1) && cpu->m_pal_shadow_enabled);
	if (!b || !b->jit_body) return nullptr;
	auto hit = [&](void* body) -> void* {
		if (link_cache)
			cpu->m_jit->patch_edge(link_cache, target,
				cpu->m_jit->vgen() | (b->pal_shadow ? (U64(1) << 63) : 0), body, b->asm_global,
				b->jit_body_same_page);
		cpu->m_jit->jcache_fill(target, b->pal_shadow, body, (u32)access.asn);
		cpu->m_jit->note_jmp_hit();
		return body;
	};
	// Every family validates the full target, including PAL cache sources.
	// The dispatcher handles faults; this resolver only observes executable sources.
	const u64 gen = cpu->m_jit->vgen();
	const auto mapping = cpu->probe_instruction_source(target);
	if (!mapping.valid) return nullptr;   // let the dispatcher fault it in
	if (mapping.physical != b->phys || mapping.asm_global != b->asm_global)
	{
		// Caught a stale block: the page was remapped without flushing the JIT cache. Bail so the
		// dispatcher re-records/recompiles. Rate-limited log -- this firing confirms the stale chain.
		static int n = 0;
		if (n++ < 50)
			printf("[JIT][CPU%d] INDIRECT STALE: target=%016llx block_phys=%016llx -- recompiling\n",
				(int)cpu->state.iProcNum, (unsigned long long) target, (unsigned long long) b->phys);
		return nullptr;
	}
	b->vgen = gen;                                             // re-validated -> fast path henceforth
	cpu->m_jit->authorize_native(b, (uint32_t)access.mode);
	return hit(b->jit_body);
}
#endif

/**
 * Check if threads are still running.
 *
 * Calibrate the CPU timing loop.
 **/
void CAlphaCPU::check_state()
{
	if (myThread && !myThread->isRunning())
		FAILURE(Thread, "CPU thread has died");

#if !defined(CONSTANT_TIME_FACTOR)
	if (state.instruction_count > 0)
	{
		// correct CPU timing loop...
		u64 icount = state.instruction_count;
		u64 cc = cc_large;
		u64 time = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start_time).count();
		s64 ce = cc_per_instruction;

		u64 cc_aim = time * cpu_hz / 1000000; // microsecond resolution
		u64 ce_aim = cc_aim / icount;

		s64 icount_lapse = icount - prev_icount;
		s64 cc_diff = cc_aim - cc;
		s64 ce_diff = (s64)((float)cc_diff / (float)icount_lapse);

		s64 ce_new = ce_aim + ce_diff;
		if (ce_new < 1)
			ce_new = 1;
		if (ce_new > 200)
			ce_new = 200;

		if (ce_new != ce)
		{

			//    printf("                                     time %12" PRId64 " | prev %12" PRId64 "  \n",time,prev_time);
			//    printf("          count lapse %12" PRId64 " | curr %12" PRId64 " | prev %12" PRId64 "  \n",icount_lapse,icount,prev_icount);
			//    printf("cc %12" PRId64 " | aim %12" PRId64 " | diff %12" PRId64 " | prev %12" PRId64 "  \n",cc,cc_aim,cc_diff,prev_cc);
			//    printf("ce %12" PRId64 " | aim %12" PRId64 " | diff %12" PRId64 " | new  %12" PRId64 "  \n",ce,ce_aim,ce_diff,ce_new);
			//    printf("==========================================================================  \n");
			cc_per_instruction = ce_new;
			//    printf("cpu %d speed factor: %d\n",get_cpuid(),ce_new);
		}

		prev_cc = cc;
		prev_icount = icount;
		prev_time = time;
	}
#endif
	return;
}

void CAlphaCPU::count_down_irq_timers(int step)
{
	// The countdown and irq_h() must serialize the entire timer/line transition.
	// An atomic countdown alone could still assert EIR after a concurrent cancel.
	std::lock_guard<std::mutex> irq_lock(m_irq_lock);
	bool timers_pending = false;
	for (int line = 0; line < 6; ++line)
	{
		int& timer = state.irq_h_timer[line];
		if (!timer)
			continue;
		if (timer <= step)
		{
			timer = 0;
			state.eir |= (U64(0x1) << line);
#ifdef JIT_STATS
			m_stat_kick[4]++;
#endif
			state.check_int = true;
		}
		else
		{
			timer -= step;
			timers_pending = true;
		}
	}
	// Publish once, under the same lock used when a device arms or cancels a timer.
	state.check_timers = timers_pending;
}

u64 CAlphaCPU::write_dpc_tag(u64 virt_page, u64 phys) const
{
#ifdef ES40_JIT
	return virt_page | (cSystem->ll_page_watched(phys) ? kDpcLLWatchTag : 0);
#else
	(void)phys;
	return virt_page;
#endif
}

void CAlphaCPU::promote_write_dpc_page(u64 phys)
{
#ifdef ES40_JIT
	const u64 page = phys & ~U64(0x1FFF);
	for (auto& dpc : data_page_cache[1])
		if (dpc.virt_page != ~U64(0) && dpc.valid && dpc.phys_base == page)
			dpc.virt_page |= kDpcLLWatchTag;
#else
	(void)phys;
#endif
}

/**
 * \brief Called each clock-cycle.
 *
 * This is where the actual CPU emulation takes place. Each clocktick, one instruction
 * is processed by the processor. The instruction pipeline is not emulated, things are
 * complicated enough as it is. The one exception is the instruction cache, which is
 * implemented, to accomodate self-modifying code. The instruction cache can be disabled
 * if self-modifying code is not expected.
 **/
void CAlphaCPU::execute()
{
#ifdef ES40_JIT
	// Debugger/firmware stepping can also fill the write DPC, so it must take
	// part in the LL watch handshake even when called outside jit_run.
	CSystem::JitExecutionGuard execution(cSystem, state.iProcNum);
#endif
	u32 ins;
	int i = 0;
	u64 phys_address;
	u64 temp_64;
	u64 temp_64_1;
	u64 temp_64_2;
	UFP ufp1;
	UFP ufp2;

	bool pbc = false;

	int opcode;
	int function;

#ifndef ES40_JIT
	// ---- Batch loop: execute up to 512 instructions before returning ----
	int _batch_budget = 512;
	u64 _cc_accum = 0;      // accumulated cycle counts (flushed every 32 insns)
	int _icount_accum = 0;  // accumulated instruction count
	const u64 _cc_per_ins = cc_per_instruction;  // cache in register
#else
	constexpr int _icount_accum = 0;
	const u64 _cc_per_ins = cc_per_instruction;
#endif

#ifndef ES40_JIT
	{
		const auto now = std::chrono::steady_clock::now();

		// Wall-clock RPCC at batch granularity - same semantics as the JIT build. The
		// old per-instruction advance ran at cc_per_instruction rate, which lags real
		// time while the check_state feedback converges; SRM's cycles-per-tick speed
		// calibration measured that lag consistently and locked in a low CPU speed.
		sync_cc_wallclock();

		service_interval_timer(now);
		_batch_budget = cSystem->service_device_deadlines(now, _batch_budget);
	}

_next_instruction:
	if (--_batch_budget <= 0)
	{
		// Flush remaining accumulated counters before returning. state.cc is wall-clock
		// (advanced at batch top); _cc_accum only feeds cc_large for the legacy
		// check_state speed-factor feedback.
		state.instruction_count += _icount_accum;
		cc_large += _cc_accum;
		return;
	}
#endif

#if defined(MIPS_ESTIMATE)

	// Calculate simulated performance statistics
	if (++count >= MIPS_INTERVAL)
	{
		clock_t current = clock();

		if (saved > 0)
		{
			double  secs = (current - saved) / (double)CLOCKS_PER_SEC;
			double  ips = MIPS_INTERVAL / secs;
			double  mips = ips / 1000000.0;
			if (max_mips < mips)
				max_mips = mips;
			if (min_mips > mips)
				min_mips = mips;
			printf("ES40 MIPS (%3.1f sec):: current: %5.3f, min: %5.3f, max: %5.3f\n",
				secs, mips, min_mips, max_mips);
		}

		saved = current;
		count = 0;
	}
#endif
#if defined(IDB)
	char* funcname = 0;
	dbg_string[0] = '\0';
#if !defined(LS_MASTER) && !defined(LS_SLAVE)
	dbg_strptr = dbg_string;
#endif
#endif
	state.current_pc = state.pc;

#ifndef ES40_JIT
	if (m_profile.pal.interpreter_step)
		m_profile.pal.interpreter_step(*this);
#endif

	// Service interrupts
	if (DO_ACTION)
	{
#ifndef ES40_JIT
		// We're actually executing code. Cycle counter should be updated, interrupt and interrupt
		// timer status needs to be checked, and the next instruction should be fetched from the
		// instruction cache.
		// Increase the cycle counter if it is currently enabled.
		_icount_accum++;
		_cc_accum += _cc_per_ins;

		if ((_batch_budget & 31) == 0)
		{
			// Flush accumulated counters to state. state.cc is wall-clock (batch top);
			// _cc_accum only feeds cc_large for the check_state speed-factor feedback.
			state.instruction_count += _icount_accum;
			_icount_accum = 0;
			cc_large += _cc_accum;
			_cc_accum = 0;

			// There are one or more active delayed irq_h interrupts. Go through the 6
			// irq_h timers, decrease them as needed, and set the interrupt if the timer
			// reaches 0. Batch to reduce memory ops.
			if (state.check_timers)
				count_down_irq_timers(32);
		}
#else
		// New unwound interpreter / future JIT path

		state.instruction_count++;
		cc_large += _cc_per_ins;
		// state.cc (RPCC) is pinned to wall-clock * cpu_hz at the jit_run boundary, not advanced
		// per-instruction here - interpreter can't run RPCC ahead of wall time.

		// Process delayed irq_h timers one instruction at a time.
		if (state.check_timers)
			count_down_irq_timers(1);
#endif

		if (state.check_int && !(state.pc & 1))
		{
			// Clear the interrupt doorbell up front. A remote irq_h() (e.g. an IPI from
			// another CPU) sets eir then re-raises check_int; clearing first guarantees a
			// cross-thread re-raise is re-checked next tick rather than lost by a late clear.
			state.check_int = false;

			// One or more of the variables that affect interrupt status have changed, and we are not
			// currently inside PALmode. It is not certain that this means we hava an interrupt to
			// service, but we might have. This needs to be checked.


			switch (m_profile.interrupt.service(*this))
			{
			case AlphaInterruptResult::EnterPAL:
				GO_PAL(AlphaPALException::Interrupt);
#ifndef ES40_JIT
				goto _next_instruction;
#else
				return;
#endif
			case AlphaInterruptResult::Return:
				return;
			case AlphaInterruptResult::Continue:
				break;
			}

		}

		// If profiling is enabled, increase the profiling counter for the current block of addresses.
#if defined(PROFILE)
		PROFILE_DO(state.pc);
#endif

		if (fetch_instruction(&ins))
			ES40_EXECUTE_END();

	}           // if (DO_ACTION)
	else
	{

		// We're not really executing any code (DO_ACTION is false); that means that we're
		// in a debugging session, and just listing instructions at a particular address.
		// In this case, we treat the program counter as a physical address.
		ins = (u32)(cSystem->ReadMem(state.pc, 32, this));
#if defined(DEBUG_ARC)
		if (state.current_pc < 0x10000) {
			printf("PC=%016" PRIx64 " ins=%08x\n", state.current_pc, ins);
		}
#endif
	}

	// Increase the program counter. The current value is retained in state.current_pc.
#if defined(IDB)
	next_pc();
#else
	state.pc += 4;
#endif

	// Clear "always zero" registers. The last instruction might have written something to
	// one of these registers.
	state.r[31] = 0;
	state.f[31] = 0;

	// Decode and dispatch opcode. This is kept very compact using the OP-macro defined in
	// cpu_debug.h. For the normal emulator, this simply calls the DO_<mnemonic> macro defined
	// in one of the other cpu_*.h files; but for the interactive debugger, it will also do
	// disassembly, where the second parameter to the macro (e.g. R12_R3) determines the
	// formatting applied to the operands. The macro ends with "return 0;".
#if defined(IDB)
	last_instruction = ins;
#endif
	opcode = ins >> 26;

	// Check extensions before retirement; allow debugger listings.
	if (!m_profile.supports_instruction(ins)
#if defined(IDB)
		&& !bListing
#endif
		) {
		GO_PAL(AlphaPALException::OpcodeDecode);
		ES40_EXECUTE_END();
	}

	// Retire before operand checks and exceptions.
	if (m_profile.retires_instruction_at_decode(ins)
#if defined(IDB)
		&& !bListing
#endif
		)
		ES40_EXECUTE_END();

	if ((m_profile.requires_fen_at_decode(ins)
		|| m_profile.requires_fen_for_fpcr(ins, state.fpcr))
#if defined(IDB)
		&& !bListing
#endif
		) {
		GO_PAL(AlphaPALException::FloatingPointDisabled);
		ES40_EXECUTE_END();
	}

	switch (opcode)
	{
	case 0x00:  // CALL_PAL
		function = ins & 0x1fffffff;
		OP(CALL_PAL, PAL);

		//    switch (function)
		//    {
		//      case 0x123401: OP_FNC(vmspal_int_read_ide, NOP);
		//      default: OP(CALL_PAL,PAL);
		//    }
	case 0x08:
		OP(LDA, MEM);

	case 0x09:
		OP(LDAH, MEM);

	case 0x0a:
		OP(LDBU, MEM);

	case 0x0b:
		OP(LDQ_U, MEM);

	case 0x0c:
		OP(LDWU, MEM);

	case 0x0d:
		OP(STW, MEM);

	case 0x0e:
		OP(STB, MEM);

	case 0x0f:
		OP(STQ_U, MEM);

	case 0x10:  // INTA* instructions
		function = (ins >> 5) & 0x7f;
		switch (function)
		{
		case 0x40:  OP(ADDL_V, R12_R3);
		case 0x00:  OP(ADDL, R12_R3);
		case 0x02:  OP(S4ADDL, R12_R3);
		case 0x49:  OP(SUBL_V, R12_R3);
		case 0x09:  OP(SUBL, R12_R3);
		case 0x0b:  OP(S4SUBL, R12_R3);
		case 0x0f:  OP(CMPBGE, R12_R3);
		case 0x12:  OP(S8ADDL, R12_R3);
		case 0x1b:  OP(S8SUBL, R12_R3);
		case 0x1d:  OP(CMPULT, R12_R3);
		case 0x60:  OP(ADDQ_V, R12_R3);
		case 0x20:  OP(ADDQ, R12_R3);
		case 0x22:  OP(S4ADDQ, R12_R3);
		case 0x69:  OP(SUBQ_V, R12_R3);
		case 0x29:  OP(SUBQ, R12_R3);
		case 0x2b:  OP(S4SUBQ, R12_R3);
		case 0x2d:  OP(CMPEQ, R12_R3);
		case 0x32:  OP(S8ADDQ, R12_R3);
		case 0x3b:  OP(S8SUBQ, R12_R3);
		case 0x3d:  OP(CMPULE, R12_R3);
		case 0x4d:  OP(CMPLT, R12_R3);
		case 0x6d:  OP(CMPLE, R12_R3);
		default:    UNKNOWN2;
		}
		break;

	case 0x11:  // INTL* instructions
		function = (ins >> 5) & 0x7f;
		switch (function)
		{
		case 0x00:  OP(AND, R12_R3);
		case 0x08:  OP(BIC, R12_R3);
		case 0x14:  OP(CMOVLBS, R12_R3);
		case 0x16:  OP(CMOVLBC, R12_R3);
		case 0x20:  OP(BIS, R12_R3);
		case 0x24:  OP(CMOVEQ, R12_R3);
		case 0x26:  OP(CMOVNE, R12_R3);
		case 0x28:  OP(ORNOT, R12_R3);
		case 0x40:  OP(XOR, R12_R3);
		case 0x44:  OP(CMOVLT, R12_R3);
		case 0x46:  OP(CMOVGE, R12_R3);
		case 0x48:  OP(EQV, R12_R3);
		case 0x61:  OP(AMASK, R2_R3);
		case 0x64:  OP(CMOVLE, R12_R3);
		case 0x66:  OP(CMOVGT, R12_R3);
		case 0x6c:  OP(IMPLVER, X_R3);
		default:    UNKNOWN2;
		}
		break;

	case 0x12:  // INTS* instructions
		function = (ins >> 5) & 0x7f;
		switch (function)
		{
		case 0x02:  OP(MSKBL, R12_R3);
		case 0x06:  OP(EXTBL, R12_R3);
		case 0x0b:  OP(INSBL, R12_R3);
		case 0x12:  OP(MSKWL, R12_R3);
		case 0x16:  OP(EXTWL, R12_R3);
		case 0x1b:  OP(INSWL, R12_R3);
		case 0x22:  OP(MSKLL, R12_R3);
		case 0x26:  OP(EXTLL, R12_R3);
		case 0x2b:  OP(INSLL, R12_R3);
		case 0x30:  OP(ZAP, R12_R3);
		case 0x31:  OP(ZAPNOT, R12_R3);
		case 0x32:  OP(MSKQL, R12_R3);
		case 0x34:  OP(SRL, R12_R3);
		case 0x36:  OP(EXTQL, R12_R3);
		case 0x39:  OP(SLL, R12_R3);
		case 0x3b:  OP(INSQL, R12_R3);
		case 0x3c:  OP(SRA, R12_R3);
		case 0x52:  OP(MSKWH, R12_R3);
		case 0x57:  OP(INSWH, R12_R3);
		case 0x5a:  OP(EXTWH, R12_R3);
		case 0x62:  OP(MSKLH, R12_R3);
		case 0x67:  OP(INSLH, R12_R3);
		case 0x6a:  OP(EXTLH, R12_R3);
		case 0x72:  OP(MSKQH, R12_R3);
		case 0x77:  OP(INSQH, R12_R3);
		case 0x7a:  OP(EXTQH, R12_R3);
		default:    UNKNOWN2;
		}
		break;

	case 0x13:  // INTM* instructions
		function = (ins >> 5) & 0x7f;
		switch (function)  // ignore /V for now
		{
		case 0x40:  OP(MULL_V, R12_R3);
		case 0x00:  OP(MULL, R12_R3);
		case 0x60:  OP(MULQ_V, R12_R3);
		case 0x20:  OP(MULQ, R12_R3);
		case 0x30:  OP(UMULH, R12_R3);
		default:    UNKNOWN2;
		}
		break;

	case 0x14:          // ITFP* instructions
		function = (ins >> 5) & 0x7ff;
		switch (function)
		{
		case 0x004:
			OP(ITOFS, R1_F3);

		case 0x00a:
		case 0x08a:
		case 0x10a:
		case 0x18a:
		case 0x40a:
		case 0x48a:
		case 0x50a:
		case 0x58a:
			OP(SQRTF, F2_F3);

		case 0x00b:
		case 0x04b:
		case 0x08b:
		case 0x0cb:
		case 0x10b:
		case 0x14b:
		case 0x18b:
		case 0x1cb:
		case 0x50b:
		case 0x54b:
		case 0x58b:
		case 0x5cb:
		case 0x70b:
		case 0x74b:
		case 0x78b:
		case 0x7cb:
			OP(SQRTS, F2_F3);

		case 0x014:
			OP(ITOFF, R1_F3);

		case 0x024:
			OP(ITOFT, R1_F3);

		case 0x02a:
		case 0x0aa:
		case 0x12a:
		case 0x1aa:
		case 0x42a:
		case 0x4aa:
		case 0x52a:
		case 0x5aa:
			OP(SQRTG, F2_F3);

		case 0x02b:
		case 0x06b:
		case 0x0ab:
		case 0x0eb:
		case 0x12b:
		case 0x16b:
		case 0x1ab:
		case 0x1eb:
		case 0x52b:
		case 0x56b:
		case 0x5ab:
		case 0x5eb:
		case 0x72b:
		case 0x76b:
		case 0x7ab:
		case 0x7eb:
			OP(SQRTT, F2_F3);

		default:
			UNKNOWN2;
		}
		break;

	case 0x15:          // FLTV* instructions
		function = (ins >> 5) & 0x7ff;
		switch (function)
		{
		case 0x0a5:
		case 0x4a5:
			OP(CMPGEQ, F12_F3);

		case 0x0a6:
		case 0x4a6:
			OP(CMPGLT, F12_F3);

		case 0x0a7:
		case 0x4a7:
			OP(CMPGLE, F12_F3);

		case 0x03c:
		case 0x0bc:
			OP(CVTQF, F2_F3);

		case 0x03e:
		case 0x0be:
			OP(CVTQG, F2_F3);

		default:
			if (function & 0x200)
			{
				UNKNOWN2;
			}

			switch (function & 0x7f)
			{
			case 0x000: OP(ADDF, F12_F3);
			case 0x001: OP(SUBF, F12_F3);
			case 0x002: OP(MULF, F12_F3);
			case 0x003: OP(DIVF, F12_F3);
			case 0x01e: OP(CVTDG, F2_F3);
			case 0x020: OP(ADDG, F12_F3);
			case 0x021: OP(SUBG, F12_F3);
			case 0x022: OP(MULG, F12_F3);
			case 0x023: OP(DIVG, F12_F3);
			case 0x02c: OP(CVTGF, F12_F3);
			case 0x02d: OP(CVTGD, F2_F3);
			case 0x02f: OP(CVTGQ, F2_F3);
			default:    UNKNOWN2;
			}
			break;
		}
		break;

	case 0x16:          // FLTI* instructions
		function = (ins >> 5) & 0x7ff;
		switch (function)
		{
		case 0x0a4:
		case 0x5a4:
			OP(CMPTUN, F12_F3);

		case 0x0a5:
		case 0x5a5:
			OP(CMPTEQ, F12_F3);

		case 0x0a6:
		case 0x5a6:
			OP(CMPTLT, F12_F3);

		case 0x0a7:
		case 0x5a7:
			OP(CMPTLE, F12_F3);

		case 0x2ac:
		case 0x6ac:
			OP(CVTST, F2_F3);

		default:
			if (((function & 0x600) == 0x200) || ((function & 0x500) == 0x400))
			{
				UNKNOWN2;
			}

			switch (function & 0x3f)
			{
			case 0x00:  OP(ADDS, F12_F3);
			case 0x01:  OP(SUBS, F12_F3);
			case 0x02:  OP(MULS, F12_F3);
			case 0x03:  OP(DIVS, F12_F3);
			case 0x20:  OP(ADDT, F12_F3);
			case 0x21:  OP(SUBT, F12_F3);
			case 0x22:  OP(MULT, F12_F3);
			case 0x23:  OP(DIVT, F12_F3);
			case 0x2c:  OP(CVTTS, F2_F3);
			case 0x2f:  OP(CVTTQ, F2_F3);
			case 0x3c:  if ((function & 0x300) == 0x100) { UNKNOWN2; }OP(CVTQS, F2_F3);
			case 0x3e:  if ((function & 0x300) == 0x100) { UNKNOWN2; }OP(CVTQT, F2_F3);
			default:    UNKNOWN2;
			}
			break;
		}
		break;

	case 0x17:          // FLTL* instructions
		function = (ins >> 5) & 0x7ff;
		switch (function)
		{
		case 0x010:
			OP(CVTLQ, F2_F3);

		case 0x020:
			OP(CPYS, F12_F3);

		case 0x021:
			OP(CPYSN, F12_F3);

		case 0x022:
			OP(CPYSE, F12_F3);

		case 0x024:
			OP(MT_FPCR, X_F1);

		case 0x025:
			OP(MF_FPCR, X_F1);

		case 0x02a:
			OP(FCMOVEQ, F12_F3);

		case 0x02b:
			OP(FCMOVNE, F12_F3);

		case 0x02c:
			OP(FCMOVLT, F12_F3);

		case 0x02d:
			OP(FCMOVGE, F12_F3);

		case 0x02e:
			OP(FCMOVLE, F12_F3);

		case 0x02f:
			OP(FCMOVGT, F12_F3);

		case 0x030:
		case 0x130:
		case 0x530:
			OP(CVTQL, F12_F3);

		default:
			UNKNOWN2;
		}
		break;

	case 0x18:          // MISC* instructions
		function = (ins & 0xffff);
		switch (function)
		{
		case 0x0000:  OP(TRAPB, NOP);
		case 0x0400:  OP(EXCB, NOP);
		case 0x4000:  OP(MB, NOP);
		case 0x4400:  OP(WMB, NOP);
		case 0x4800:  OP(IMB, NOP);
		case 0x8000:  OP(FETCH, NOP);
		case 0xA000:  OP(FETCH_M, NOP);
		case 0xC000:  OP(RPCC, X_R1);
		case 0xE000:  OP(RC, X_R1);
		case 0xE800:  OP(ECB, NOP);
		case 0xF000:  OP(RS, X_R1);
		case 0xF800:  OP(WH64, NOP);
		case 0xFC00:  OP(WH64EN, NOP);
		default:      UNKNOWN2;
		}
		break;

	case 0x19:          // HW_MFPR (PALRES)
		// The family decides access; rejection uses the shared OPCDEC entry path.
		if (!pal_hardware_instruction_valid(ins)) {
			GO_PAL(AlphaPALException::OpcodeDecode);
			ES40_EXECUTE_END();
		}
		OP(HW_MFPR, MFPR);

	case 0x1a:          // JSR* instructions
		OP(JMP, JMP);

	case 0x1b:          // PAL reserved - HW_LD (PALRES)
	{
		if (!pal_hardware_instruction_valid(ins)) {
			GO_PAL(AlphaPALException::OpcodeDecode);
			ES40_EXECUTE_END();
		}
		const auto hw_load = alpha_decode_hw_load(m_profile.hw_load, ins);
		function = (ins >> 12) & 0xf; // Report the raw form for unknown loads.
		if (hw_load.size_bits == 64)
		{
			OP(HW_LDQ, HW_LD);
		}
		else
		{
			OP(HW_LDL, HW_LD);
		}
	}

	case 0x1c:          // FPTI* instructions
		function = (ins >> 5) & 0x7f;
		switch (function)
		{
		case 0x00:  OP(SEXTB, R2_R3);
		case 0x01:  OP(SEXTW, R2_R3);
		case 0x30:  OP(CTPOP, R2_R3);
		case 0x31:  OP(PERR, R2_R3);
		case 0x32:  OP(CTLZ, R2_R3);
		case 0x33:  OP(CTTZ, R2_R3);
		case 0x34:  OP(UNPKBW, R2_R3);
		case 0x35:  OP(UNPKBL, R2_R3);
		case 0x36:  OP(PKWB, R2_R3);
		case 0x37:  OP(PKLB, R2_R3);
		case 0x38:  OP(MINSB8, R12_R3);
		case 0x39:  OP(MINSW4, R12_R3);
		case 0x3a:  OP(MINUB8, R12_R3);
		case 0x3b:  OP(MINUW4, R12_R3);
		case 0x3c:  OP(MAXUB8, R12_R3);
		case 0x3d:  OP(MAXUW4, R12_R3);
		case 0x3e:  OP(MAXSB8, R12_R3);
		case 0x3f:  OP(MAXSW4, R12_R3);
		case 0x70:  OP(FTOIT, F1_R3);
		case 0x78:  OP(FTOIS, F1_R3);
		default:    UNKNOWN2;
		}
		break;

	case 0x1d:          // HW_MTPR (PALRES)
		if (!pal_hardware_instruction_valid(ins)) {
			GO_PAL(AlphaPALException::OpcodeDecode);
			ES40_EXECUTE_END();
		}
		OP(HW_MTPR, MTPR);

	case 0x1e:          // HW_RET (PALRES)
	{
		if (!pal_hardware_instruction_valid(ins)) {
			GO_PAL(AlphaPALException::OpcodeDecode);
			ES40_EXECUTE_END();
		}
		const auto hw_return = alpha_pal_return_descriptor(m_profile.pal, ins);
		OP(HW_RET, RET);
	}

	case 0x1f:          // HW_ST (PALRES)
	{
		if (!pal_hardware_instruction_valid(ins)) {
			GO_PAL(AlphaPALException::OpcodeDecode);
			ES40_EXECUTE_END();
		}
		const auto hw_store = alpha_decode_hw_store(m_profile.hw_store, ins);
		function = (ins >> 12) & 0xf; // Report the raw form for unknown stores.
		if (hw_store.size_bits == 64)
		{
			OP(HW_STQ, HW_ST);
		}
		else
		{
			OP(HW_STL, HW_ST);
		}
	}

	case 0x20:
		OP(LDF, FMEM);

	case 0x21:
		OP(LDG, FMEM);

	case 0x22:
		OP(LDS, FMEM);

	case 0x23:
		OP(LDT, FMEM);

	case 0x24:
		OP(STF, FMEM);

	case 0x25:
		OP(STG, FMEM);

	case 0x26:
		OP(STS, FMEM);

	case 0x27:
		OP(STT, FMEM);

	case 0x28:
		OP(LDL, MEM);

	case 0x29:
		OP(LDQ, MEM);

	case 0x2a:
		OP(LDL_L, MEM);

	case 0x2b:
		OP(LDQ_L, MEM);

	case 0x2c:
		OP(STL, MEM);

	case 0x2d:
		OP(STQ, MEM);

	case 0x2e:
		OP(STL_C, MEM);

	case 0x2f:
		OP(STQ_C, MEM);

	case 0x30:
		OP(BR, BR);

	case 0x31:
		OP(FBEQ, FCOND);

	case 0x32:
		OP(FBLT, FCOND);

	case 0x33:
		OP(FBLE, FCOND);

	case 0x34:
		OP(BSR, BSR);

	case 0x35:
		OP(FBNE, FCOND);

	case 0x36:
		OP(FBGE, FCOND);

	case 0x37:
		OP(FBGT, FCOND);

	case 0x38:
		OP(BLBC, COND);

	case 0x39:
		OP(BEQ, COND);

	case 0x3a:
		OP(BLT, COND);

	case 0x3b:
		OP(BLE, COND);

	case 0x3c:
		OP(BLBS, COND);

	case 0x3d:
		OP(BNE, COND);

	case 0x3e:
		OP(BGE, COND);

	case 0x3f:
		OP(BGT, COND);

	default:
		UNKNOWN1;
	}

#ifndef ES40_JIT
	goto _next_instruction;
#else
	return;
#endif
}

#if defined(IDB)

/**
 * \brief Produce disassembly-listing without marker
 *
 * \param from    Address of first instruction to be disassembled.
 * \param to      Address of instruction following the last instruction to
 *                be disassembled.
 **/
void CAlphaCPU::listing(u64 from, u64 to)
{
	listing(from, to, 0);
}

/**
 * \brief Produce disassembly-listing with marker
 *
 * \param from    Address of first instruction to be disassembled.
 * \param to      Address of instruction following the last instruction to
 *                be disassembled.
 * \param mark    Address of instruction to be underlined with a marker line.
 **/
void CAlphaCPU::listing(u64 from, u64 to, u64 mark)
{
	printf("%%CPU-I-LISTNG: Listing from %016" PRIx64 " to %016" PRIx64 "\n", from, to);

	u64   iSavedPC;
	bool  bSavedDebug;
	iSavedPC = state.pc;
	bSavedDebug = bDisassemble;
	bDisassemble = true;
	bListing = true;
	for (state.pc = from; state.pc <= to;)
	{
		execute();
		if (state.pc == mark)
			printf("^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^\n");
	}

	bListing = false;
	state.pc = iSavedPC;
	bDisassemble = bSavedDebug;
}

u64 CAlphaCPU::get_instruction_count()
{
	return state.instruction_count;
}
#endif

void CAlphaCPU::dump_registers() const
{
	auto print_register = [](char prefix, int reg, u64 value, int position)
	{
		if (position)
			putchar(position % 4 == 0 ? '\n' : ' ');
		if (reg < 10)
			putchar(prefix);
		printf("%d:%016" PRIx64, reg, value);
	};

	for (int reg = 0; reg < 32; reg++)
		print_register('R', reg, state.r[reg], reg);
	printf("\n\n");

	int shadows = 0;
	for (int reg = 0; reg < 32; reg++)
	{
		const int slot = m_profile.register_bank.slot(reg, true);
		if (slot != reg)
			print_register('S', reg, state.r[slot], shadows++);
	}
	if (shadows)
		printf("\n\n");

	for (int reg = 0; reg < 32; reg++)
		print_register('F', reg, state.f[reg], reg);
	putchar('\n');
}

// Older indexed snapshots put BIU_CTL here. Its reserved bits leave these markers free.
static constexpr u64 kEv4CacheSnapshotMarker = UINT64_MAX;
static constexpr u64 kEv4BiuSnapshotMarker = UINT64_MAX - 1;
static constexpr u64 kEv4BcacheTagSnapshotMarker = UINT64_MAX - 2;
struct Ev4CacheSnapshotHeader
{
	u64 biu_control;
	u64 abox_control;
	u64 dcache_lines;
};
static_assert(offsetof(Ev4BIUDiagnostics, bc_tag) == 24 && sizeof(Ev4BIUDiagnostics) == 32);

/**
 * Save state to a Virtual Machine State file.
 **/
int CAlphaCPU::SaveState(FILE* f)
{
	const auto& signature = m_profile.cpu_state.snapshot_signature;
	if (!signature)
	{
		printf("%s: CPU profile has no snapshot signature.\n", devid_string);
		return -1;
	}

	const bool save_swap = m_profile.ipr_write.indexed != nullptr;
	const auto& cache = m_ev4_bcache;
	const auto& dcache = m_ev4_dcache;
	const auto& biu = m_ev4_biu;
	const bool save_biu = save_swap && (!cache.tags.empty() || biu.bus_address || biu.fill_address || biu.status ||
		biu.fill_syndrome || biu.bus_unlocked || biu.fill_unlocked || biu.bc_tag || biu.bc_tag_unlocked);
	const bool save_dcache = save_swap && (save_biu || dcache.control || !dcache.lines.empty());
	const bool save_cache = save_swap && (save_dcache || cache.control || !cache.tags.empty());
	const u64 cache_word = save_biu ? kEv4BcacheTagSnapshotMarker : save_dcache ? kEv4CacheSnapshotMarker : cache.control;
	const Ev4CacheSnapshotHeader header{cache.control, dcache.control, dcache.lines.size()};
	const size_t dcache_bytes = dcache.lines.size() * sizeof(Ev4Dcache::Line);
	const long ss = static_cast<long>(sizeof(state) + (save_swap ? sizeof(m_pal_temp_write) : 0)
		+ (save_cache ? sizeof(cache_word) + cache.tags.size() * sizeof(u64) : 0)
		+ (save_dcache ? sizeof(header) + dcache_bytes : 0) + (save_biu ? sizeof(biu) : 0));
	if (fwrite(&signature->begin, sizeof(signature->begin), 1, f) != 1 ||
		fwrite(&ss, sizeof(ss), 1, f) != 1 ||
		fwrite(&state, sizeof(state), 1, f) != 1 ||
		(save_swap && fwrite(&m_pal_temp_write, sizeof(m_pal_temp_write), 1, f) != 1) ||
		(save_cache && fwrite(&cache_word, sizeof(cache_word), 1, f) != 1) ||
		(save_dcache && fwrite(&header, sizeof(header), 1, f) != 1) ||
		(save_biu && fwrite(&biu, sizeof(biu), 1, f) != 1) ||
		(save_cache && !cache.tags.empty() &&
			fwrite(cache.tags.data(), sizeof(u64), cache.tags.size(), f) != cache.tags.size()) ||
		(save_dcache && dcache_bytes && fwrite(dcache.lines.data(), dcache_bytes, 1, f) != 1) ||
		fwrite(&signature->end, sizeof(signature->end), 1, f) != 1)
		return -1;
	printf("%s: %d bytes saved.\n", devid_string, (int)ss);
	return 0;
}

/**
 * Restore state from a Virtual Machine State file.
 **/
int CAlphaCPU::RestoreState(FILE* f)
{
	const auto& signature = m_profile.cpu_state.snapshot_signature;
	if (!signature)
	{
		printf("%s: CPU profile has no snapshot signature.\n", devid_string);
		return -1;
	}

	long    ss;
	u32     m1;
	u32     m2;
	size_t  r;

	r = fread(&m1, sizeof(u32), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	if (m1 != signature->begin)
	{
		printf("%s: MAGIC 1 does not match!\n", devid_string);
		return -1;
	}

	r = fread(&ss, sizeof(long), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	const bool indexed = m_profile.ipr_write.indexed != nullptr;
	const long swap_size = sizeof(state) + sizeof(m_pal_temp_write);
	const long cache_header = swap_size + sizeof(u64);
	const bool has_cache = indexed && ss >= cache_header;
	const bool has_swap = indexed && (ss == swap_size || has_cache);
	if (ss != sizeof(state) && !has_swap)
	{
		printf("%s: STRUCT SIZE does not match!\n", devid_string);
		return -1;
	}

	Ev4Bcache cache;
	Ev4Dcache dcache;
	Ev4BIUDiagnostics diagnostics{};
	std::vector<u8> saved(has_swap ? swap_size : sizeof(state));
	if (fread(saved.data(), saved.size(), 1, f) != 1 ||
		(has_cache && fread(&cache.control, sizeof(cache.control), 1, f) != 1))
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}
	const bool has_bc_tag = has_cache && cache.control == kEv4BcacheTagSnapshotMarker;
	if (has_cache)
	{
		long bytes = ss - cache_header;
		const size_t biu_bytes = has_bc_tag ? sizeof(diagnostics) :
			cache.control == kEv4BiuSnapshotMarker ? offsetof(Ev4BIUDiagnostics, bc_tag) : 0;
		if (biu_bytes || cache.control == kEv4CacheSnapshotMarker)
		{
			Ev4CacheSnapshotHeader header;
			if (bytes < static_cast<long>(sizeof(header)) || fread(&header, sizeof(header), 1, f) != 1 ||
				(header.abox_control & ~Ev4Dcache::control_mask) ||
				(header.dcache_lines != 0 && header.dcache_lines != Ev4Dcache::line_count))
			{
				printf("%s: invalid EV4 cache header!\n", devid_string);
				return -1;
			}
			bytes -= static_cast<long>(sizeof(header) + header.dcache_lines * sizeof(Ev4Dcache::Line));
			cache.control = header.biu_control;
			dcache.control = header.abox_control;
			dcache.lines.resize(static_cast<size_t>(header.dcache_lines));
		}
		if (biu_bytes)
		{
			if (bytes < static_cast<long>(biu_bytes) || fread(&diagnostics, biu_bytes, 1, f) != 1 ||
				diagnostics.bus_unlocked > 1 || diagnostics.fill_unlocked > 1 || diagnostics.bc_tag_unlocked > 1 ||
				(diagnostics.bc_tag >> 23))
			{
				printf("%s: invalid EV4 BIU diagnostics!\n", devid_string);
				return -1;
			}
			bytes -= static_cast<long>(biu_bytes);
		}
		const long min_bytes = Ev4Bcache::line_count(0) * sizeof(u64);
		const long max_bytes = Ev4Bcache::line_count(U64(7) << 28) * sizeof(u64);
		if (bytes && (bytes < min_bytes || bytes > max_bytes || (bytes & (bytes - 1))))
		{
			printf("%s: invalid EV4 Bcache size!\n", devid_string);
			return -1;
		}
		cache.tags.resize(bytes / sizeof(u64));
	}
	if ((!cache.tags.empty() && fread(cache.tags.data(), sizeof(u64), cache.tags.size(), f) != cache.tags.size()) ||
		(!dcache.lines.empty() && fread(dcache.lines.data(), sizeof(Ev4Dcache::Line), dcache.lines.size(), f) != dcache.lines.size()))
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	r = fread(&m2, sizeof(u32), 1, f);
	if (r != 1)
	{
		printf("%s: unexpected end of file!\n", devid_string);
		return -1;
	}

	if (m2 != signature->end)
	{
		printf("%s: MAGIC 2 does not match!\n", devid_string);
		return -1;
	}

	if (!dcache.valid_lines(dram_size))
	{
		printf("%s: invalid EV4 Dcache line!\n", devid_string);
		return -1;
	}
	if (cache.control & ~Ev4Bcache::control_mask)
	{
		printf("%s: invalid EV4 Bcache control!\n", devid_string);
		return -1;
	}
	for (size_t i = 0; i < cache.tags.size(); ++i)
	{
		if (cache.tags[i] == UINT64_MAX) continue;
		const u64 tag = has_bc_tag ? (cache.tags[i] & ~u64(Ev4Bcache::dirty)) : cache.tags[i];
		// A physical cache tag can outlive the memory bank mapping that supplied it.
		if (tag >> 34 || (tag & 31) || ((tag >> 5) & (cache.tags.size() - 1)) != i)
		{
			printf("%s: invalid EV4 Bcache tag!\n", devid_string);
			return -1;
		}
	}
	memcpy(&state, saved.data(), sizeof(state));
	if (has_swap)
		memcpy(&m_pal_temp_write, saved.data() + sizeof(state), sizeof(m_pal_temp_write));
	else
		m_pal_temp_write = {};
	if (indexed)
	{
		m_ev4_biu = diagnostics;
		configure_ev4_bcache(cache.control);
		m_ev4_bcache.tags.swap(cache.tags);
		configure_ev4_dcache(dcache.control, false);
		m_ev4_dcache.lines.swap(dcache.lines);
	}
	reset_idle_detector();
	printf("%s: %d bytes restored.\n", devid_string, (int)ss);
	if (m_profile.cpu_state.replaced)
		m_profile.cpu_state.replaced(*this);
	sync_register_bank();
	// RAM and TB state now belong to the restored state. Restored icache stays. Rest gets chucked.
	flush_data_page_cache();
	instruction_fetch_event(AlphaInstructionFetchEvent::Restore);
#ifdef ES40_JIT
	m_link_from = nullptr;      // pending link-patch request into pre-restore code
	if (m_jit) m_jit->flush();  // epoch bump: blocks/traces re-hash against restored RAM before running
#endif
	// The floor/debt state is intentionally not part of the legacy save-state
	// format.  Rebase it to the restored architectural counter and a fresh host
	// epoch so a restore cannot create a false jump or bill paused wall time.
	cc_last_read = state.cc;
	cc_borrow = 0;
	cc_wall_remainder = 0;
	cc_last_sync = std::chrono::steady_clock::now();

	return 0;
}

/***************************************************************************/

/**
 * \name TB
 * Translation Buffer related functions
 ******************************************************************************/

 //\{

 /**
  * \brief Find translation-buffer entry
  *
  * Try to find a translation-buffer entry that maps the page inside which
  * the specified virtual address lies.
  *
  * \param virt    Virtual address to find in translation buffer.
  * \param flags   ACCESS_EXEC determines which translation buffer to use.
  * \param asn     Address space number to match.
  * \return        Number of matching entry, or -1 if no match found.
  **/
int CAlphaCPU::FindTBEntry(u64 virt, int flags, int asn)
{
	if ((flags & ACCESS_EXEC) && m_profile.mmu_address.find_itb)
		return m_profile.mmu_address.find_itb(*this, virt);

	// Use ITB (tb[1]) if ACCESS_EXEC is set, otherwise the unified Dstream TB (tb[0]).
	int t = (flags & ACCESS_EXEC) ? TB_INDEX_ITB : TB_INDEX_DATA;
	int rw = (flags & ACCESS_WRITE) ? 1 : 0;

#define TB_ASN_MATCH(entry) ((entry).asm_bit || (entry).asn == asn)

	// Page-indexed hint first, then the last match, then the linear scan (which refills the hint).
	const u32 h = tb_idx_slot(virt);
	int i = (int)m_tb_idx[t][h] - 1;
	if (i >= 0 && state.tb[t][i].valid
		&& !((state.tb[t][i].virt ^ virt) & state.tb[t][i].match_mask)
		&& TB_ASN_MATCH(state.tb[t][i]))	return i;

	i = state.last_found_tb[t][rw];
	if (state.tb[t][i].valid
		&& !((state.tb[t][i].virt ^ virt) & state.tb[t][i].match_mask)
		&& TB_ASN_MATCH(state.tb[t][i]))	{ m_tb_idx[t][h] = (u16)(i + 1); return i; }

	const int slots = t == TB_INDEX_DATA && m_profile.tb_fill.indexed_dtb_entries
		? m_profile.tb_fill.indexed_dtb_entries : TB_ENTRIES;
	for (i = 0; i < slots; i++)
	{
		if (state.tb[t][i].valid
			&& !((state.tb[t][i].virt ^ virt) & state.tb[t][i].match_mask)
			&& TB_ASN_MATCH(state.tb[t][i]))
		{
			state.last_found_tb[t][rw] = i;
			m_tb_idx[t][h] = (u16)(i + 1);
			return i;
		}
	}

#undef TB_ASN_MATCH
	return -1;
}

int CAlphaCPU::initiate_acv_fault(u64 virt, int flags, u32 ins)
{
	int res;

	if (flags & ACCESS_EXEC)
	{
		res = m_profile.instruction_fault.handle(*this, virt, flags, ins,
			AlphaInstructionFaultSource::AddressCheck);
		return res ? res : -1;
	}

	res = m_profile.data_fault.access_violation(*this, virt, flags, ins,
		{AlphaDataFaultSource::AddressCheck});
	return res ? res : -1;
}

/**
 * \brief Translate a virtual address to a physical address.
 *
 * Translate a 64-bit virtual address into a 64-bit physical address, using
 * the page table buffers.
 *
 * The following steps are taken to resolve the address:
 *  - See if the address can be found in the translation buffer.
 *  - If not, try to load the right page table entry into the translation
 *    buffer, if this is not possible, trap to the OS.
 *  - Check access privileges.
 *  - Check fault bits.
 *  .
 *
 * \param virt    Virtual address to be translated.
 * \param phys    Pointer to where the physical address is to be returned.
 * \param flags   Set of flags that determine the exact functioning of the
 *                function. A combination of the following flags:
 *                  - ACCESS_READ   Data-read-access.
 *                  - ACCESS_WRITE  Data-write-access.
 *                  - ACCESS_EXEC   Code-read-access.
 *                  - NO_CHECK      Do not perform access checks.
 *                  - VPTE          VPTE access; if this misses, it's a double miss.
 *                  - VPTE_IFETCH   interpreter instruction-fetch origin for a VPTE data read.
 *                  - PAL_KSTACK    interpreter kernel-stack access; faults require a halt.
 *                  - FAKE          Access is not initiated by executing code, but by
 *                                  the debugger. If a translation can't be found
 *                                  through the translation buffer, don't bother.
 *                  - ALT           Use alt_cm for access checks instead of cm.
 *                  - RECUR         Recursive try. We tried to find this address
 *                                  before, added a TB entry, and now it should sail
 *                                  through.
 *                  - PROBE         Access is for a PROBER or PROBEW access; Don't
 *                                  swap in the page if it is outswapped.
 *                  - PROBEW        Access is for a PROBEW access.
 *                  .
 * \param asm_bit Status of the ASM (address space match) bit in the page-table-entry.
 * \param ins     Instruction currently being executed. Important for the correct
 *                handling of traps.
 *
 * \return        0 on success, -1 if address could not be converted without
 *                help (in this case state.pc contains the address of the
 *                next instruction to execute (PALcode or OS entry point).
 **/
int CAlphaCPU::virt2phys(u64 virt, u64* phys, int flags, bool* asm_bit, u32 ins)
{
	int   t = (flags & ACCESS_EXEC) ? TB_INDEX_ITB : TB_INDEX_DATA;
	int   i;
	int   res;

	bool  forreal = !(flags & FAKE);

#if defined IDB
	if (bListing)
	{
		*phys = virt;
		return 0;
	}
#endif
#if defined(DEBUG_TB)
	if (forreal)
#if defined(IDB)
		if (bTB_Debug)
#endif
			printf("TB %" PRIx64 ",%x: ", virt, flags);
#endif

	const auto access = m_profile.mmu_address.access(*this, flags);
	const int cm = access.mode;
	const auto address = m_profile.mmu_address.map(*this, virt, flags, cm);
	if (address.kind == AlphaMMUAddressKind::Invalid)
	{
#if defined(DEBUG_TB)
		if (forreal)
#if defined(IDB)
			if (bTB_Debug)
#endif
				printf("acv-va-form\n");
#endif
		if (!forreal)
			return -1;
		return initiate_acv_fault(virt, flags, ins);
	}

	if (address.kind == AlphaMMUAddressKind::AccessViolation)
	{
#if defined(DEBUG_TB)
		if (forreal)
#if defined(IDB)
			if (bTB_Debug)
#endif
				printf("direct-acv\n");
#endif
		if (!forreal)
			return -1;
		return initiate_acv_fault(virt, flags, ins);
	}
	if (address.kind == AlphaMMUAddressKind::Direct)
	{
		*phys = address.phys;
		if (asm_bit)
			*asm_bit = true;
#if defined(DEBUG_TB)
		if (forreal)
#if defined(IDB)
			if (bTB_Debug)
#endif
				printf("direct\n");
#endif
		return 0;
	}

	// try to find it in the translation buffer
	i = FindTBEntry(virt, flags, access.asn);

	if (i < 0)       // not found, either trap to PALcode, or try to load the TB entry and try again.
	{
		if (!forreal)  // debugger-lookup of the address
			return -1;  // report failure, and don't look any further
		res = m_profile.tb_miss.handle(*this, virt, flags, ins);
		if (res) return res;

		// Miss successfully handled. Try to get the physical address again.
		return virt2phys(virt, phys, flags | RECUR, asm_bit, ins);
	}

	// If we get here, the number of the matching TB entry is in i.
#if defined(DEBUG_TB)
	else
	{
		if (forreal)
#if defined(IDB)
			if (bTB_Debug)
#endif
				printf("entry %d - ", i);
	}
#endif
	if (!(flags & NO_CHECK))
	{

		// check if requested access is allowed.
		// WRCHK (HRM 6.4.1: HW_LD type 1012/1112 WrChk variants) requires that
		// BOTH read and write protection pass for the access mode -- fail if
		// the natural-direction access bit is clear OR (when WRCHK is set on a
		// read) the write access bit is also clear.
		if (!state.tb[t][i].access[flags & ACCESS_WRITE][cm]
			|| ((flags & WRCHK) && !state.tb[t][i].access[1][cm]))
		{
#if defined(DEBUG_TB)
			if (forreal)
#if defined(IDB)
				if (bTB_Debug)
#endif
					printf("acv\n");
#endif
			if (!forreal) // FAKE probe: report failure, don't vector the fault — caller re-runs it under the interpreter
				return -1;
			if (flags & ACCESS_EXEC)
			{

				// handle I-stream access violation
				res = m_profile.instruction_fault.handle(*this, virt, flags, ins,
					AlphaInstructionFaultSource::TranslationPermission);
				if (res) return res;
			}
			else
			{

				// Handle D-stream access violation
				res = m_profile.data_fault.access_violation(*this, virt, flags, ins,
					{AlphaDataFaultSource::TranslationBuffer, state.tb[t][i].fault[0] != 0,
					 state.tb[t][i].fault[1] != 0});
				if (res) return res;
			}
		}

		// check if requested access doesn't fault.
		// WRCHK additionally requires that the FOW bit be clear -- HRM 6.4.1
		// WrChk variants check both FOR and FOW.
		if (state.tb[t][i].fault[flags & ACCESS_MODE]
			|| ((flags & WRCHK) && state.tb[t][i].fault[1]))
		{
#if defined(DEBUG_TB)
			if (forreal)
#if defined(IDB)
				if (bTB_Debug)
#endif
					printf("fault\n");
#endif
			if (!forreal) // FAKE probe: report failure, don't vector the fault — caller re-runs it under the interpreter
				return -1;
			if (flags & ACCESS_EXEC)
			{

				// handle I-stream access fault
				res = m_profile.instruction_fault.handle(*this, virt, flags, ins,
					AlphaInstructionFaultSource::TranslationFault);
				if (res) return res;
			}
			else
			{

				// handle D-stream access fault
				res = m_profile.data_fault.access_fault(*this, virt, flags, ins,
					state.tb[t][i].fault[0] != 0, state.tb[t][i].fault[1] != 0);
				if (res) return res;
			}
		}
	}

	// No access violations or faults
	// Return the converted address
	*phys = state.tb[t][i].translated_address(virt);
	if (t == TB_INDEX_DATA && (forreal || (flags & DTB_REFERENCE)))
		note_dtb_hit(i);
	if (asm_bit)
		*asm_bit = state.tb[t][i].asm_bit ? true : false;

#if defined(DEBUG_TB)
	if (forreal)
#if defined(IDB)
		if (bTB_Debug)
#endif
			printf("phys: %" PRIx64 " - OK\n", *phys);
#endif
	return 0;
}

void CAlphaCPU::ev4_set_dtb_pointer(int next)
{
	state.next_tb[TB_INDEX_DATA] = next & (kEv4DtbEntries - 1);
	// A hit on the NLU candidate must reach the DTB even if its page was cached by the host (21064 HRM 5.3.2).
	const auto& entry = state.tb[TB_INDEX_DATA][state.next_tb[TB_INDEX_DATA]];
	if (entry.valid && !(m_ev4_dcache.control & Ev4Dcache::dtb_rr))
		invalidate_data_page_cache(entry.virt, entry.match_mask);
}

void CAlphaCPU::note_dtb_hit(int slot)
{
	if (m_profile.tb_fill.indexed_dtb_entries && slot == state.next_tb[TB_INDEX_DATA]
	    && !(m_ev4_dcache.control & Ev4Dcache::dtb_rr))
		ev4_set_dtb_pointer(slot + 1);
}

int CAlphaCPU::ev4_advance_dtb_pointer()
{
	const int slot = state.next_tb[TB_INDEX_DATA] & (kEv4DtbEntries - 1);
	ev4_set_dtb_pointer(slot + 1); // Every PTE port read or write advances, even on a refill (21064 HRM 5.3.2).
	return slot;
}

void CAlphaCPU::ev4_write_dtb_pte(u64 pte)
{
	const u64 pa = ((pte >> 32) & 0x1fffff) << 13; // DTB_PTE installs the PFN with the staged TB_TAG (21064 HRM 5.3.2).
	add_tb(state.last_tb_virt, pa, pte, ACCESS_READ, 0);
}

 /**
  * \brief Add translation-buffer entry
  *
  * Add a translation-buffer entry to one of the translation buffers.
  *
  * \param virt    Virtual address.
  * \param pte_phys Physical-address input supplied by the family fill caller.
  * \param pte_flags Family-specific fill attributes.
  * \param flags   ACCESS_EXEC determines which translation buffer to use.
  * \param asn     Address space number latched by the PAL fill port.
  **/
void CAlphaCPU::add_tb(u64 virt, u64 pte_phys, u64 pte_flags, int flags, int asn)
{
	int t = (flags & ACCESS_EXEC) ? TB_INDEX_ITB : TB_INDEX_DATA;
	int rw = (flags & ACCESS_WRITE) ? 1 : 0;
	const auto fill = m_profile.tb_fill.decode(*this, virt, pte_phys, pte_flags, flags);
	int i = -1;
	if (t == TB_INDEX_DATA && m_profile.tb_fill.indexed_dtb_entries) {
		i = ev4_advance_dtb_pointer();
	} else
	{
		const int h = (int)m_tb_idx[t][tb_idx_slot(fill.virt)] - 1;
		if (h >= 0 && state.tb[t][h].valid
			&& !((state.tb[t][h].virt ^ fill.virt) & state.tb[t][h].match_mask)
			&& (state.tb[t][h].asm_bit || state.tb[t][h].asn == asn))
			i = h;
	}

	// Check the ITB if the hint missed; an existing mapping may have different
	// permissions even when the physical address is unchanged.
	if (t == TB_INDEX_ITB && i < 0)
		i = FindTBEntry(fill.virt, flags, asn);
	const bool itb_changed = (t == TB_INDEX_ITB) && (i >= 0)
		&& (state.tb[t][i].phys != fill.phys
			|| state.tb[t][i].match_mask != fill.match_mask
			|| state.tb[t][i].keep_mask != fill.keep_mask
			|| state.tb[t][i].asm_bit != fill.asm_bit
			|| memcmp(state.tb[t][i].fault, fill.fault, sizeof(fill.fault)) != 0
			|| memcmp(state.tb[t][i].access, fill.access, sizeof(fill.access)) != 0);

	if (i < 0)
	{
		i = state.next_tb[t];
		state.next_tb[t]++;
		if (state.next_tb[t] == TB_ENTRIES)
			state.next_tb[t] = 0;
	}

	if (t == TB_INDEX_DATA)
	{
		// Invalidate both the entry being replaced and the mapping being installed. 
		if (state.tb[t][i].valid)
			invalidate_data_page_cache(state.tb[t][i].virt, state.tb[t][i].match_mask);
		invalidate_data_page_cache(fill.virt, fill.match_mask);
	}

	state.tb[t][i].match_mask = fill.match_mask;
	state.tb[t][i].keep_mask = fill.keep_mask;
	state.tb[t][i].virt = fill.virt & fill.match_mask;
	state.tb[t][i].phys = fill.phys;
	memcpy(state.tb[t][i].fault, fill.fault, sizeof(fill.fault));
	memcpy(state.tb[t][i].access, fill.access, sizeof(fill.access));
	state.tb[t][i].asm_bit = fill.asm_bit;
	state.tb[t][i].asn = asn;
	state.tb[t][i].valid = true;
#ifdef JIT_STATS
	if (t == TB_INDEX_DATA) m_stat_tb[7]++;
#endif
	state.last_found_tb[t][rw] = i;
	m_tb_idx[t][tb_idx_slot(fill.virt)] = (u16)(i + 1);

	if (itb_changed)
		itb_mapping_changed();

#if defined(DEBUG_TB_)
#if defined(IDB)
	if (bTB_Debug)
#endif
	{
		printf("Add TB---------------------------------------\n");
		printf("Map VIRT    %016" PRIx64 "\n", state.tb[t][i].virt);
		printf("Matching    %016" PRIx64 "\n", state.tb[t][i].match_mask);
		printf("And keeping %016" PRIx64 "\n", state.tb[t][i].keep_mask);
		printf("To PHYS     %016" PRIx64 "\n", state.tb[t][i].phys);
		printf("Read : %c%c%c%c %c\n", state.tb[t][i].access[0][0] ? 'K' : '-',
			state.tb[t][i].access[0][1] ? 'E' : '-',
			state.tb[t][i].access[0][2] ? 'S' : '-',
			state.tb[t][i].access[0][3] ? 'U' : '-', state.tb[t][i].fault[0] ? 'F' : '-');
		printf("Write: %c%c%c%c %c\n", state.tb[t][i].access[1][0] ? 'K' : '-',
			state.tb[t][i].access[1][1] ? 'E' : '-',
			state.tb[t][i].access[1][2] ? 'S' : '-',
			state.tb[t][i].access[1][3] ? 'U' : '-', state.tb[t][i].fault[1] ? 'F' : '-');
		printf("Exec : %c%c%c%c %c\n", state.tb[t][i].access[1][0] ? 'K' : '-',
			state.tb[t][i].access[1][1] ? 'E' : '-',
			state.tb[t][i].access[1][2] ? 'S' : '-',
			state.tb[t][i].access[1][3] ? 'U' : '-', state.tb[t][i].fault[1] ? 'F' : '-');
	}
#endif
}

void CAlphaCPU::itb_mapping_changed()
{
#ifdef ES40_JIT
	if (m_jit) m_jit->note_itb_invalidate(CJitEngine::kBumpRemap);
#endif
	instruction_fetch_event(AlphaInstructionFetchEvent::TranslationChanged);
}

/**
 * \brief Invalidate all translation-buffer entries
 *
 * Invalidate all translation-buffer entries in one of the translation buffers.
 *
 * \param flags   ACCESS_EXEC determines which translation buffer to use.
 **/
void CAlphaCPU::tbia(int flags)
{
	int t = (flags & ACCESS_EXEC) ? TB_INDEX_ITB : TB_INDEX_DATA;
#if defined(ES40_JIT) && defined(JIT_VERIFY)
	if (m_profile.ipr_write.indexed) ++m_verify_tbia[t];
#endif
	int i;
	for (i = 0; i < TB_ENTRIES; i++)
		state.tb[t][i].valid = false;
#ifdef JIT_STATS
	if (t == TB_INDEX_DATA) m_stat_tb[4]++;
#endif
	state.last_found_tb[t][0] = 0;
	state.last_found_tb[t][1] = 0;
	state.next_tb[t] = 0;
	if (t == TB_INDEX_DATA) flush_data_page_cache();
	else
	{
		instruction_fetch_event(AlphaInstructionFetchEvent::TranslationChanged);
	}
#ifdef ES40_JIT
	if (t == TB_INDEX_ITB && m_jit) m_jit->note_itb_invalidate(CJitEngine::kBumpTbia);
#endif
}

/**
 * \brief Invalidate all process-specific translation-buffer entries
 *
 * Invalidate all translation-buffer entries that do not have the ASM bit
 * set in one of the translation buffers.
 *
 * \param flags   ACCESS_EXEC determines which translation buffer to use.
 **/
void CAlphaCPU::tbiap(int flags)
{
	int t = (flags & ACCESS_EXEC) ? TB_INDEX_ITB : TB_INDEX_DATA;
	int i;
	for (i = 0; i < TB_ENTRIES; i++)
		if (!state.tb[t][i].asm_bit)
			state.tb[t][i].valid = false;
#ifdef JIT_STATS
	if (t == TB_INDEX_DATA) m_stat_tb[5]++;
#endif

	if (t == TB_INDEX_DATA) flush_data_page_cache();
	else
	{
		instruction_fetch_event(AlphaInstructionFetchEvent::TranslationChanged);
	}
#ifdef ES40_JIT
	if (t == TB_INDEX_ITB && m_jit) m_jit->note_itb_invalidate(CJitEngine::kBumpTbiap);
#endif
}

/**
 * \brief Invalidate single translation-buffer entry
 *
 * \param virt    Virtual address for which the entry should be invalidated.
 * \param flags   ACCESS_EXEC determines which translation buffer to use.
 * \param asn     Address space number to invalidate.
 **/
void CAlphaCPU::tbis(u64 virt, int flags, int asn)
{
	int t = (flags & ACCESS_EXEC) ? TB_INDEX_ITB : TB_INDEX_DATA;

	if (t == TB_INDEX_DATA)
	{
		tbis_d(virt, asn);
		return;
	}

	int i = FindTBEntry(virt, flags, asn);
	if (i >= 0)
		state.tb[t][i].valid = false;
	instruction_fetch_event(AlphaInstructionFetchEvent::TranslationChanged);
#ifdef ES40_JIT
	// Native permission proofs can outlive the ITB entry that supplied them.
	// Its original granularity hint may cover other 8 KiB pages even if today's matching entry is absent or smaller.
	// Retire all incoming links until those original translation extents are tracked with the retained proofs.
	if (m_jit) m_jit->note_itb_invalidate(CJitEngine::kBumpTbis);
#endif
}

void CAlphaCPU::tbis_d(u64 virt, int asn)
{
	bool found = false;
#ifdef JIT_STATS
	m_stat_tb[6]++;
#endif

	for (int i = 0; i < TB_ENTRIES; i++)
	{
		if (state.tb[TB_INDEX_DATA][i].valid
			&& !((state.tb[TB_INDEX_DATA][i].virt ^ virt) & state.tb[TB_INDEX_DATA][i].match_mask)
			&& (state.tb[TB_INDEX_DATA][i].asm_bit || state.tb[TB_INDEX_DATA][i].asn == asn))
		{
			invalidate_data_page_cache(state.tb[TB_INDEX_DATA][i].virt,
				state.tb[TB_INDEX_DATA][i].match_mask);
			state.tb[TB_INDEX_DATA][i].valid = false;
			found = true;
		}
	}

	// If the TB entry was already evicted, an old base-page DPC line can still exist.
	if (!found)
		invalidate_data_page_cache(virt, m_profile.tb_fill.base_page_match_mask);
}

//\}

/**
 * \brief Enable i-cache regardles of config file.
 *
 * Required for SRM-ROM decompression.
 **/
void CAlphaCPU::enable_icache()
{
	icache_enabled = true;
}

/**
 * \brief Restore i-cache after temporary ROM decompression setup.
 **/
void CAlphaCPU::restore_icache()
{
	icache_enabled = true;
}
