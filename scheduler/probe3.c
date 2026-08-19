#include <stdio.h>
#include "utlist.h"
#include "utils.h"

#include "params.h"
#include "memory_controller.h"

extern long long int CYCLE_VAL;

/* ---------------------------------------------------------------------------
 * USIMM v1.3 read scheduler + decision-space census.
 *
 *   (default)      POLICY 0 -- FCFS, identical to the provided skeleton
 *   -DPOLICY=1     POLICY 1 -- column-read priority ("page hit"), FCFS fallback
 *   -DPOLICY=2     POLICY 2 -- POLICY 1 plus DEFERRED PRECHARGE: do not close a
 *                              bank whose open row still has a pending read.
 *
 * POLICY 2 rationale. POLICY 1 already serves every ISSUABLE read on an open
 * row before precharging. What it does not protect is a queued read to that
 * open row which is merely not issuable this cycle -- the row gets closed and
 * must be activated again later. Finding N established that activate count
 * predicts the sign of the EDP change, so activates are the thing to attack.
 *
 * Scope: read path only. On black+freq, 58.4% of precharges are issued by the
 * write drain and are NOT protected here. Extending the rule to the write path
 * is a separate experiment: the write queue already reaches WQ_CAPACITY and
 * main.c treats a full write queue as a fetch stall.
 *
 * It cannot deadlock -- a protected row's reader is blocked only by a timing
 * constraint, which resolves in bounded time -- but it CAN idle the channel.
 * idle_due_to_defer counts that cost directly.
 *
 * Adds a per-cycle census of what the scheduler was choosing BETWEEN:
 *   - read queue occupancy histogram
 *   - histogram of how many queued reads were issuable this cycle
 *   - realchoice_cycles: cycles with >=2 issuable reads targeting >=2 DISTINCT
 *     (rank,bank,row) triples. This is the ONLY kind of cycle in which a
 *     page-hit policy can decide differently from FCFS. If it is rare, every
 *     policy in this family is capped no matter how clever it is.
 *
 * All probe output goes to stderr. Nothing is written to stdout: the graded
 * EDP is parsed from stdout and a probe that contaminates it would invalidate
 * the measurement it exists to explain.
 *
 * EXIT TEST: stdout must remain byte-identical to the uninstrumented builds
 * for BOTH policies. The census must not perturb the model it observes.
 * ------------------------------------------------------------------------- */

#ifndef POLICY
#define POLICY 0
#endif

#define POLICY_FCFS   0
#define POLICY_ROWHIT 1
#define POLICY_DEFER  2

#define N_CMDS 9
static const char * cmd_name[N_CMDS] = {
	"ACT", "COL_RD", "PRE", "COL_WR",
	"PWR_DN_SLOW", "PWR_DN_FAST", "PWR_UP", "REF", "NOP"
};

#define NBUCK 11
static const char * bucket_name[NBUCK] = {
	"0","1","2","3","4","5-7","8-15","16-31","32-63","64-127","128+"
};
static int bucket_of(long long int n)
{
	if (n <= 4) return (int)n;
	if (n <   8) return 5;
	if (n <  16) return 6;
	if (n <  32) return 7;
	if (n <  64) return 8;
	if (n < 128) return 9;
	return 10;
}

#define MAX_DISTINCT 32

/* ---- probe state. Written only; never read by a scheduling decision. ---- */
static long long int p_sched_calls   [MAX_NUM_CHANNELS];
static long long int p_read_hit      [MAX_NUM_CHANNELS];
static long long int p_read_fcfs     [MAX_NUM_CHANNELS];
static long long int p_write_issued  [MAX_NUM_CHANNELS];
static long long int p_idle_read     [MAX_NUM_CHANNELS];
static long long int p_idle_write    [MAX_NUM_CHANNELS];
static long long int p_read_cmd      [MAX_NUM_CHANNELS][N_CMDS];
static long long int p_write_cmd     [MAX_NUM_CHANNELS][N_CMDS];
static long long int p_max_read_wait [MAX_NUM_CHANNELS];
static long long int p_sum_read_wait [MAX_NUM_CHANNELS];
static long long int p_n_read_wait   [MAX_NUM_CHANNELS];

/* ---- decision-space census ---- */
static long long int p_rq_hist       [MAX_NUM_CHANNELS][NBUCK];
static long long int p_rq_sum        [MAX_NUM_CHANNELS];
static long long int p_rq_max        [MAX_NUM_CHANNELS];
static long long int p_wq_sum        [MAX_NUM_CHANNELS];
static long long int p_wq_max        [MAX_NUM_CHANNELS];
static long long int p_iss_hist      [MAX_NUM_CHANNELS][NBUCK];
static long long int p_iss_sum       [MAX_NUM_CHANNELS];
static long long int p_readmode      [MAX_NUM_CHANNELS];
static long long int p_choice        [MAX_NUM_CHANNELS];  /* >=2 issuable reads   */
static long long int p_realchoice    [MAX_NUM_CHANNELS];  /* ...on >=2 distinct rows */
static long long int p_distinct_sum  [MAX_NUM_CHANNELS];
static long long int p_defer_pre     [MAX_NUM_CHANNELS];  /* protected PREs skipped */
static long long int p_idle_defer    [MAX_NUM_CHANNELS];  /* cycles idled because of it */

static void probe_sample_queues(int channel)
{
	long long int rq = read_queue_length[channel];
	long long int wq = write_queue_length[channel];

	p_rq_hist[channel][bucket_of(rq)]++;
	p_rq_sum[channel] += rq;
	if (rq > p_rq_max[channel]) p_rq_max[channel] = rq;
	p_wq_sum[channel] += wq;
	if (wq > p_wq_max[channel]) p_wq_max[channel] = wq;
}

/* Called only in read-drain mode: censuses the actual decision available. */
static void probe_sample_choice(int channel)
{
	request_t * p;
	int n_iss = 0, n_distinct = 0, i, found;
	int ranks[MAX_DISTINCT], banks[MAX_DISTINCT];
	long long int rows[MAX_DISTINCT];

	p_readmode[channel]++;

	LL_FOREACH(read_queue_head[channel], p) {
		if (!p->command_issuable) continue;
		n_iss++;

		found = 0;
		for (i = 0; i < n_distinct; i++) {
			if (ranks[i] == p->dram_addr.rank &&
			    banks[i] == p->dram_addr.bank &&
			    rows[i]  == p->dram_addr.row) { found = 1; break; }
		}
		if (!found && n_distinct < MAX_DISTINCT) {
			ranks[n_distinct] = p->dram_addr.rank;
			banks[n_distinct] = p->dram_addr.bank;
			rows [n_distinct] = p->dram_addr.row;
			n_distinct++;
		}
	}

	p_iss_sum[channel] += n_iss;
	p_iss_hist[channel][bucket_of(n_iss)]++;
	p_distinct_sum[channel] += n_distinct;
	if (n_iss >= 2) {
		p_choice[channel]++;
		if (n_distinct >= 2) p_realchoice[channel]++;
	}
}

static void probe_note(int channel, request_t * req, int is_read, int via_hit)
{
	long long int wait = CYCLE_VAL - req->arrival_time;
	int c = (int)req->next_command;

	if (c < 0 || c >= N_CMDS) c = N_CMDS - 1;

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

#if POLICY >= POLICY_ROWHIT
/* Returns 1 if this request's row is already open in its bank. NOTE: proven
   equivalent to (req->next_command == COL_READ_CMD) -- see commit c4. */
static int is_row_hit(int channel, request_t * req)
{
	int rank = req->dram_addr.rank;
	int bank = req->dram_addr.bank;

	return (dram_state[channel][rank][bank].state == ROW_ACTIVE) &&
	       (dram_state[channel][rank][bank].active_row == req->dram_addr.row);
}
#endif

#if POLICY == POLICY_DEFER
/* Returns 1 if this bank has a row open AND some read still queued for that
   exact row. Closing such a bank throws away an activation that will have to
   be paid again. */
static int open_row_has_pending_read(int channel, int rank, int bank)
{
	request_t * p;
	long long int open;

	if (dram_state[channel][rank][bank].state != ROW_ACTIVE) return 0;
	open = dram_state[channel][rank][bank].active_row;

	LL_FOREACH(read_queue_head[channel], p) {
		if (p->dram_addr.rank == rank &&
		    p->dram_addr.bank == bank &&
		    p->dram_addr.row  == open) return 1;
	}
	return 0;
}
#endif

void schedule(int channel)
{
	request_t * rd_ptr  = NULL;
	request_t * wr_ptr  = NULL;
	request_t * chosen  = NULL;
	int via_hit = 0;
	int deferred = 0;

	p_sched_calls[channel]++;
	probe_sample_queues(channel);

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
		probe_sample_choice(channel);

#if POLICY >= POLICY_ROWHIT
		/* PASS 1 -- column reads on an already-open row. */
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
		/* PASS 2 -- first issuable request in arrival order. Under POLICY 2 a
		   precharge that would close a still-wanted row is skipped instead. */
		if(!chosen)
		{
			LL_FOREACH(read_queue_head[channel], rd_ptr)
			{
				if(!rd_ptr->command_issuable) continue;
#if POLICY == POLICY_DEFER
				if(rd_ptr->next_command == PRE_CMD &&
				   open_row_has_pending_read(channel,
				                             rd_ptr->dram_addr.rank,
				                             rd_ptr->dram_addr.bank))
				{
					p_defer_pre[channel]++;
					deferred = 1;
					continue;
				}
#endif
				chosen = rd_ptr;
				break;
			}
			if(!chosen && deferred) p_idle_defer[channel]++;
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
		        (POLICY == POLICY_DEFER)  ? "defer"  :
		        (POLICY == POLICY_ROWHIT) ? "rowhit" : "fcfs");

		fprintf(stderr, "PROBE ch=%d sched_calls        %lld\n", ch, p_sched_calls[ch]);
		fprintf(stderr, "PROBE ch=%d read_issued_hit    %lld\n", ch, p_read_hit[ch]);
		fprintf(stderr, "PROBE ch=%d read_issued_fcfs   %lld\n", ch, p_read_fcfs[ch]);
		fprintf(stderr, "PROBE ch=%d write_issued       %lld\n", ch, p_write_issued[ch]);
		fprintf(stderr, "PROBE ch=%d idle_in_read_mode  %lld\n", ch, p_idle_read[ch]);
		fprintf(stderr, "PROBE ch=%d idle_in_drain_mode %lld\n", ch, p_idle_write[ch]);
		fprintf(stderr, "PROBE ch=%d defer_pre_skips    %lld\n", ch, p_defer_pre[ch]);
		fprintf(stderr, "PROBE ch=%d idle_due_to_defer  %lld\n", ch, p_idle_defer[ch]);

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

		/* ---- decision-space census ---- */
		fprintf(stderr, "PROBE ch=%d read_mode_cycles   %lld\n", ch, p_readmode[ch]);
		fprintf(stderr, "PROBE ch=%d choice_cycles      %lld\n", ch, p_choice[ch]);
		fprintf(stderr, "PROBE ch=%d realchoice_cycles  %lld\n", ch, p_realchoice[ch]);
		if (p_readmode[ch]) {
			fprintf(stderr, "PROBE ch=%d realchoice_pct     %.5f\n",
			        ch, 100.0 * (double)p_realchoice[ch] / (double)p_readmode[ch]);
			fprintf(stderr, "PROBE ch=%d mean_issuable      %.5f\n",
			        ch, (double)p_iss_sum[ch] / (double)p_readmode[ch]);
			fprintf(stderr, "PROBE ch=%d mean_distinct_rows %.5f\n",
			        ch, (double)p_distinct_sum[ch] / (double)p_readmode[ch]);
		}
		if (p_sched_calls[ch]) {
			fprintf(stderr, "PROBE ch=%d mean_read_qlen     %.5f\n",
			        ch, (double)p_rq_sum[ch] / (double)p_sched_calls[ch]);
			fprintf(stderr, "PROBE ch=%d mean_write_qlen    %.5f\n",
			        ch, (double)p_wq_sum[ch] / (double)p_sched_calls[ch]);
		}
		fprintf(stderr, "PROBE ch=%d max_read_qlen      %lld\n", ch, p_rq_max[ch]);
		fprintf(stderr, "PROBE ch=%d max_write_qlen     %lld\n", ch, p_wq_max[ch]);

		for (i = 0; i < NBUCK; i++)
			if (p_rq_hist[ch][i])
				fprintf(stderr, "PROBE ch=%d rqlen_%-14s %lld\n",
				        ch, bucket_name[i], p_rq_hist[ch][i]);
		for (i = 0; i < NBUCK; i++)
			if (p_iss_hist[ch][i])
				fprintf(stderr, "PROBE ch=%d issuable_%-11s %lld\n",
				        ch, bucket_name[i], p_iss_hist[ch][i]);

		/* framework counters -- maintained by memory_controller.c, never printed */
		fprintf(stderr, "PROBE ch=%d fw_activates       %lld\n", ch, acts);
		fprintf(stderr, "PROBE ch=%d fw_activates_read  %lld\n", ch, acts_rd);
		fprintf(stderr, "PROBE ch=%d fw_activates_write %lld\n", ch, acts_wr);
		fprintf(stderr, "PROBE ch=%d fw_activates_spec  %lld\n", ch, acts_spec);
		fprintf(stderr, "PROBE ch=%d fw_precharges      %lld\n", ch, pres);
	}
	fflush(stderr);
}
