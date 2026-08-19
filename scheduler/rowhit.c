#include <stdio.h>
#include "utlist.h"
#include "utils.h"

#include "memory_controller.h"

extern long long int CYCLE_VAL;

/* ---------------------------------------------------------------------------
 * Page-hit (row-buffer hit) read scheduler.
 *
 * Derived from the provided scheduler-fcfs.c skeleton. The write-drain
 * hysteresis below is copied VERBATIM and is deliberately not a variable in
 * this experiment. The only behavioural change is in the read path: prefer a
 * read whose row is already open, and fall back to FCFS when none exists.
 *
 * Why this should help. Serving a read from a row that is already open costs
 * a single COL_READ. Serving one from a different row costs PRE + ACT + COL,
 * paying t_RP + t_RCD of latency and the activate/precharge energy on top.
 *
 *      row already open (page hit)     |  COL_RD |
 *      different row (row conflict)    |  PRE  |  ACT  |  COL_RD |
 *                                       <--- t_RP --><-- t_RCD -->
 *
 * Storage overhead: none. The open-row identity is already maintained by the
 * framework in dram_state[][][].active_row; this scheduler reads it and holds
 * no state of its own.
 * ------------------------------------------------------------------------- */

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

/* Returns 1 if this request's row is already open in its bank, so that
   issuing it needs only a column command -- no precharge, no activate. */
static int is_row_hit(int channel, request_t * req)
{
	int rank = req->dram_addr.rank;
	int bank = req->dram_addr.bank;

	return (dram_state[channel][rank][bank].state == ROW_ACTIVE) &&
	       (dram_state[channel][rank][bank].active_row == req->dram_addr.row);
}

void schedule(int channel)
{
	request_t * rd_ptr = NULL;
	request_t * wr_ptr = NULL;


	/* ---- write drain policy: unchanged from the skeleton ---- */

	// if in write drain mode, keep draining writes until the
	// write queue occupancy drops to LO_WM
	if (drain_writes[channel] && (write_queue_length[channel] > LO_WM)) {
	  drain_writes[channel] = 1; // Keep draining.
	}
	else {
	  drain_writes[channel] = 0; // No need to drain.
	}

	// initiate write drain if either the write queue occupancy
	// has reached the HI_WM , OR, if there are no pending read
	// requests
	if(write_queue_length[channel] > HI_WM)
	{
		drain_writes[channel] = 1;
	}
	else {
	  if (!read_queue_length[channel])
	    drain_writes[channel] = 1;
	}


	// If in write drain mode, look through all the write queue
	// elements (already arranged in the order of arrival), and
	// issue the command for the first request that is ready
	if(drain_writes[channel])
	{

		LL_FOREACH(write_queue_head[channel], wr_ptr)
		{
			if(wr_ptr->command_issuable)
			{
				issue_request_command(wr_ptr);
				break;
			}
		}
		return;
	}


	/* ---- read selection: the one thing this scheduler changes ---- */

	if(!drain_writes[channel])
	{
		// PASS 1 -- page hits first.
		// Walk the read queue in arrival order and issue the first
		// request that is both issuable now and targets a row that is
		// already open in its bank. Arrival order is preserved among
		// equally eligible hits, so the tie-break stays FCFS.
		LL_FOREACH(read_queue_head[channel], rd_ptr)
		{
			if(rd_ptr->command_issuable && is_row_hit(channel, rd_ptr))
			{
				issue_request_command(rd_ptr);
				return;
			}
		}

		// PASS 2 -- no page hit was available this cycle.
		// Fall back to the skeleton's behaviour exactly: issue the
		// first issuable request in arrival order. If nothing is
		// issuable, issue nothing this cycle.
		LL_FOREACH(read_queue_head[channel], rd_ptr)
		{
			if(rd_ptr->command_issuable)
			{
				issue_request_command(rd_ptr);
				break;
			}
		}
		return;
	}
}

void scheduler_stats()
{
  /* Nothing to print for now. */
}
