#include <stdio.h>
#include "utlist.h"
#include "utils.h"

#include "params.h"
#include "memory_controller.h"

extern long long int CYCLE_VAL;

/* ---------------------------------------------------------------------------
 * Instrumented read scheduler for USIMM v1.3.
 *
 * ONE file, TWO policies, selected at compile time:
 *
 *   (default)      POLICY 0 -- FCFS, identical to the provided skeleton
 *   -DPOLICY=1     POLICY 1 -- page-hit priority, FCFS fallback
 *
 * The instrumentation is byte-identical between the two builds, so any
 * difference in the probe output is attributable to the policy alone.
 *
 * ALL probe output goes to stderr. Nothing is ever written to stdout: the
 * graded EDP result is parsed from stdout and a probe that contaminates it
 * would invalidate the measurement it exists to explain.
 *
 * The probe must be proven INERT before its numbers are believed: a build
 * with POLICY=0 must reproduce the uninstrumented FCFS stdout byte for byte,
 * and POLICY=1 must reproduce the uninstrumented page-hit stdout likewise.
 * ------------------------------------------------------------------------- */

#ifndef POLICY
#define POLICY 0
#endif

#define POLICY_FCFS   0
#define POLICY_ROWHIT 1

/* command_t has 9 members: ACT, COL_RD, PRE, COL_WR, PWR_DN_SLOW,
   PWR_DN_FAST, PWR_UP, REF, NOP */
#define N_CMDS 9
static const char * cmd_name[N_CMDS] = {
	"ACT", "COL_RD", "PRE", "COL_WR",
	"PWR_DN_SLOW", "PWR_DN_FAST", "PWR_UP", "REF", "NOP"
};

/* ---- probe state. Written only; never read by a scheduling decision. ---- */
static long long int p_sched_calls   [MAX_NUM_CHANNELS];
static long long int p_read_hit      [MAX_NUM_CHANNELS];  /* issued via pass 1 */
static long long int p_read_fcfs     [MAX_NUM_CHANNELS];  /* issued via pass 2 */
static long long int p_write_issued  [MAX_NUM_CHANNELS];
static long long int p_idle_read     [MAX_NUM_CHANNELS];  /* read mode, nothing issuable */
static long long int p_idle_write    [MAX_NUM_CHANNELS];  /* drain mode, nothing issuable */
static long long int p_read_cmd      [MAX_NUM_CHANNELS][N_CMDS];
static long long int p_write_cmd     [MAX_NUM_CHANNELS][N_CMDS];
static long long int p_max_read_wait [MAX_NUM_CHANNELS];
static long long int p_sum_read_wait [MAX_NUM_CHANNELS];
static long long int p_n_read_wait   [MAX_NUM_CHANNELS];

static void probe_note(int channel, request_t * req, int is_read, int via_hit)
{
	long long int wait = CYCLE_VAL - req->arrival_time;
	int c = (int)req->next_command;

	if (c < 0 || c >= N_CMDS) c = N_CMDS - 1;   /* fold anything unexpected into NOP */

	if (is_read) {
		if (via_hit) p_read_hit[channel]++; else p_read_fcfs[channel]++;
		p_read_cmd[channel][c]++;
		p_sum_read_wait[channel] += wait;
		p_n_read_wait[channel]++;
		if (wait > p_max_read_wait[channel]) p_max_read_wait[channel] = wait;
	} else {
		p_write_issued[channel]++;
		p_write_cmd[channel][c]++;
	}
}

void init_scheduler_vars()
{
	// initialize all scheduler variables here

	return;
}

// write queue high water mark; begin draining writes if write queue exceeds this value
#define HI_WM 40

// end write queue drain once write queue has this many writes in it
#define LO_WM 20

// 1 means we are in write-drain mode for that channel
int drain_writes[MAX_NUM_CHANNELS];

/* Returns 1 if this request's row is already open in its bank, so issuing it
   needs only a column command -- no precharge, no activate. */
static int is_row_hit(int channel, request_t * req)
{
	int rank = req->dram_addr.rank;
	int bank = req->dram_addr.bank;

	return (dram_state[channel][rank][bank].state == ROW_ACTIVE) &&
	       (dram_state[channel][rank][bank].active_row == req->dram_addr.row);
}

void schedule(int channel)
{
	request_t * rd_ptr  = NULL;
	request_t * wr_ptr  = NULL;
	request_t * chosen  = NULL;
	int via_hit = 0;

	p_sched_calls[channel]++;

	/* ---- write drain policy: unchanged from the skeleton ---- */

	if (drain_writes[channel] && (write_queue_length[channel] > LO_WM)) {
	  drain_writes[channel] = 1; // Keep draining.
	}
	else {
	  drain_writes[channel] = 0; // No need to drain.
	}

	if(write_queue_length[channel] > HI_WM)
	{
		drain_writes[channel] = 1;
	}
	else {
	  if (!read_queue_length[channel])
	    drain_writes[channel] = 1;
	}

	if(drain_writes[channel])
	{
		LL_FOREACH(write_queue_head[channel], wr_ptr)
		{
			if(wr_ptr->command_issuable)
			{
				chosen = wr_ptr;
				break;
			}
		}
		if(chosen) {
			probe_note(channel, chosen, 0, 0);
			issue_request_command(chosen);
		} else {
			p_idle_write[channel]++;
		}
		return;
	}

	/* ---- read selection ---- */

	if(!drain_writes[channel])
	{
#if POLICY == POLICY_ROWHIT
		// PASS 1 -- page hits first, arrival order preserved among hits.
		LL_FOREACH(read_queue_head[channel], rd_ptr)
		{
			if(rd_ptr->command_issuable && is_row_hit(channel, rd_ptr))
			{
				chosen = rd_ptr;
				via_hit = 1;
				break;
			}
		}
#endif
		// PASS 2 -- skeleton behaviour: first issuable request in arrival order.
		if(!chosen)
		{
			LL_FOREACH(read_queue_head[channel], rd_ptr)
			{
				if(rd_ptr->command_issuable)
				{
					chosen = rd_ptr;
					break;
				}
			}
		}

		if(chosen) {
			probe_note(channel, chosen, 1, via_hit);
			issue_request_command(chosen);
		} else {
			p_idle_read[channel]++;
		}
		return;
	}
}

void scheduler_stats()
{
	int ch, rank, bank, i;

	for (ch = 0; ch < NUM_CHANNELS; ch++) {

		long long int acts = 0, acts_rd = 0, acts_wr = 0, acts_spec = 0, pres = 0;

		for (rank = 0; rank < NUM_RANKS; rank++) {
			acts += stats_num_activate[ch][rank];
			for (bank = 0; bank < NUM_BANKS; bank++) {
				acts_rd   += stats_num_activate_read[ch][rank][bank];
				acts_wr   += stats_num_activate_write[ch][rank][bank];
				acts_spec += stats_num_activate_spec[ch][rank][bank];
				pres      += stats_num_precharge[ch][rank][bank];
			}
		}

		fprintf(stderr, "PROBE ch=%d policy=%d %s\n", ch, POLICY,
		        (POLICY == POLICY_ROWHIT) ? "rowhit" : "fcfs");

		fprintf(stderr, "PROBE ch=%d sched_calls        %lld\n", ch, p_sched_calls[ch]);
		fprintf(stderr, "PROBE ch=%d read_issued_hit    %lld\n", ch, p_read_hit[ch]);
		fprintf(stderr, "PROBE ch=%d read_issued_fcfs   %lld\n", ch, p_read_fcfs[ch]);
		fprintf(stderr, "PROBE ch=%d write_issued       %lld\n", ch, p_write_issued[ch]);
		fprintf(stderr, "PROBE ch=%d idle_in_read_mode  %lld\n", ch, p_idle_read[ch]);
		fprintf(stderr, "PROBE ch=%d idle_in_drain_mode %lld\n", ch, p_idle_write[ch]);

		for (i = 0; i < N_CMDS; i++)
			if (p_read_cmd[ch][i])
				fprintf(stderr, "PROBE ch=%d read_cmd_%-11s %lld\n",
				        ch, cmd_name[i], p_read_cmd[ch][i]);
		for (i = 0; i < N_CMDS; i++)
			if (p_write_cmd[ch][i])
				fprintf(stderr, "PROBE ch=%d write_cmd_%-10s %lld\n",
				        ch, cmd_name[i], p_write_cmd[ch][i]);

		fprintf(stderr, "PROBE ch=%d max_read_wait      %lld\n", ch, p_max_read_wait[ch]);
		if (p_n_read_wait[ch])
			fprintf(stderr, "PROBE ch=%d mean_read_wait     %.5f\n",
			        ch, (double)p_sum_read_wait[ch] / (double)p_n_read_wait[ch]);

		/* framework counters -- maintained by memory_controller.c, never printed */
		fprintf(stderr, "PROBE ch=%d fw_activates       %lld\n", ch, acts);
		fprintf(stderr, "PROBE ch=%d fw_activates_read  %lld\n", ch, acts_rd);
		fprintf(stderr, "PROBE ch=%d fw_activates_write %lld\n", ch, acts_wr);
		fprintf(stderr, "PROBE ch=%d fw_activates_spec  %lld\n", ch, acts_spec);
		fprintf(stderr, "PROBE ch=%d fw_precharges      %lld\n", ch, pres);
		fprintf(stderr, "PROBE ch=%d fw_page_hits       %lld\n", ch, stats_page_hits[ch]);
	}
	fflush(stderr);
}
