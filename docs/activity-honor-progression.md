# Activity-based honor progression — stage 1 (draft)
 
This is a tested **policy and settlement-calculation prototype**, plus a
standalone correction for calendar-day/boundary arithmetic. The new progression
policy is **not connected to server maintenance** in this stage. Installing this
branch does not activate population-independent progression. No live database
operations or configuration changes are part of this stage.

## Agreed policy and provisional parameters

Honor means ordinary earned CP, not lifetime kill count or hours logged in.
Keep PvP eligibility and existing anti-farm/diminishing-return logic. A week
with positive honorable CP is honor-active; a login without PvP does not count.
A dishonorable kill still carries its existing immediate penalty. DK-only
weeks incur no additional weekly decay.

| Parameter | Human-owned accounts | Autonomous accounts |
| --- | ---: | ---: |
| RP per earned honor | 0.5 | 0.5 |
| Weekly RP earnings cap, before decay | 6,000 | 5,000 |
| Active-week decay | 5% of current RP | 20% of current RP |
| Decay cap | 50% of earned RP | None |
| Honor-inactive week decay | 0 | 0 |
| Maximum visual rank | 14 (65,000 RP ceiling) | 11 (49,999 RP ceiling) |
| Minimum weekly honorable kills for an award | Existing MinHonorKills (15) | Same |

Earnings are population-independent. Below the minimum kills, a human earns
no RP and suffers no weekly decay (because the decay cap is zero). An autonomous
account below the minimum with positive CP earns no RP but does suffer its normal
active-week decay. This distinction is intentional. Honor from BG objectives is
eligible CP but does not itself count as a kill.

Provisional progression from zero under a qualifying human activity week repeated
without gaps:

| Earned honor/week | Award/week before decay | Active weeks to 60,000 RP |
| ---: | ---: | ---: |
| 12,000 or more | 6,000 | 14 |
| 10,000 | 5,000 | 18 |
| 8,000 | 4,000 | 24 |
| 6,000 | 3,000 | 34 |
| 4,000 | 2,000 | 54 |
| 2,000 | 1,000 | 114 |

These are simulations, not measurements of the live realm. Bot cap 5,000
and 20% decay yield an equilibrium of 25,000 RP for a bot earning its cap each
active week, approximately the Rank 7 threshold (floating-point convergence may
stop just below it). Rank 11 remains a **hard configurable safety ceiling**, not a
target reachable under these provisional bot economics. Sustaining 45,000 RP
would require about 9,000 earned RP per active week; a lower weekly earnings cap
than 6,000 cannot support that at 20% decay. No queue or participation limits
belong in this policy, only rank accounting. Existing equipment is not modified.

## Account identification

The current Playerbots fork's RandomPlayerbotFactory::LoadRandomBotAccounts
queries realmd account usernames with the configured random bot account prefix.
Its deployment example sets AiPlayerbot.RandomBotAccountPrefix = RNDBOT.
PlayerbotAIConfig::IsInRandomAccountList uses that persistent account list.
However, World starts honor maintenance *before* Playerbots initializes; relying
on its runtime list would misidentify startup settlement. Read realmd account
IDs/names directly once per settlement, matching a configured reserved literal
prefix case-insensitively (default RNDBOT), not a SQL LIKE wildcard. Do not
classify by AI control status, online status, character GUID, or group membership:
a user-owned alt temporarily under bot control is still human-owned. If account
classification cannot be resolved, fail without advancing the payment marker.

## Findings in current runtime code

- Formulas.h derives the RP distribution from rounded percentile slots. The
  highest 0.2% bracket gets zero slots below 250 eligible faction participants.
  Collapsed honor breakpoints also permit invalid interpolation denominators.
- ObjectMgr::DistributeRankPoints calls CalculateRpDecay (which returns the
  **new total**), then persists that total plus the weekly earning again.
- Player::UpdateHonor adds only the cached weekly earning to stored RP, not
  the corresponding decay; the preview/persisted RP meanings diverge.
- Weekly SELECT/DELETE ranges overlapped on maintenance day, and last week's
  first day could be archived early. The encoded date is sortable, not a linear
  integer day, so arithmetic plus/minus seven failed across New Year.
  This stage corrects those range/date calculations without changing the stored
  date representation.
- ObjectMgr::FlushRankPoints queues asynchronous SQL writes then
  World::ServerMaintenanceStart saves currently logged-in sessions with stale
  in-memory values, potentially overwriting the archived rating/kill updates.
  The world session collection is also not sufficient for all autonomous bots.
- Player::_SaveHonorCP persists new kills during save. Maintenance must account
  for pending saved and unsaved online honor before finalizing the closed week.
- A DK penalty currently derives from displayed rank and then stores the result.
  With a retained-week preview this can bake the preview award into stored RP
  prematurely. The new mode should use authoritative settled RP instead.
- CommitTransactionDirect presently ignores the execution result and reports
  success unconditionally. Calling it directly can also overtake earlier queued
  player saves. It cannot be relied on to advance a durable payment marker
  without an ordered-write barrier and propagating the actual SQL result.
- Player login query snapshots can be prepared before settlement and consumed
  after it. Refresh the authoritative honor fields and retained rows for such
  a login or use a generation check.

The existing non-calendar RP lifecycle issues are intentionally **not changed
by stage 1**. A math-only switch wired into DistributeRankPoints would be unsafe.

## Stage 2 implementation contract

Add an opt-in, restart-only config namespace (proposed names, not read in stage 1):
 
    Honor.Progression.Enabled = 0
    Honor.Progression.RPPerHonor = 0.5
    Honor.Progression.PlayerWeeklyCap = 6000
    Honor.Progression.BotWeeklyCap = 5000
    Honor.Progression.PlayerDecay = 0.05
    Honor.Progression.PlayerDecayEarnedCap = 0.5
    Honor.Progression.BotDecay = 0.20
    Honor.Progression.BotMaxRank = 11
    Honor.Progression.BotAccountPrefix = RNDBOT

Require positive/finite validated rates, sensible caps, legal rank and nonempty
prefix. Do not silently switch back to legacy mode on an already-settled DB.
Changing MaintenanceDay after activation requires explicit boundary migration.

Use a small additive character database table containing a single exclusive
`settled_until` honor date marker. This is a proposed schema, not an applied
migration or currently executed SQL. No existing rank table rebuild is needed.
Keep rank points authoritative in characters.stored_honor_rating. Keep last
week CP records only to serve Last week stats until they age out; do not add a
preview earning on top of the authoritative stored RP in the activity mode.

1. At cutover, stop the server gracefully, back up the character DB, make a
   read-only report of retained honor dates/points and stored RP, then confirm
   migration boundaries against that report. In legacy semantics, the most
   recent retained completed week has not been reflected in stored RP. For
   first activation only, initialize the marker to zero and settle retained
   completed CP once *if inspection confirms it is unpaid*. Never recompute
   history from missing CP, and do not auto-repair already inflated historical
   RP without separate data review. Current open-week rows remain unprocessed.
2. At weekly settlement, drain prior async character writes in FIFO order on
   the DB worker (promise/barrier operation), then persist pending honor rows
   for all online character objects, including bots and teleporting characters.
   This happens on the world thread after map workers have joined, not on the
   DB worker itself. Confirm transaction success; retain pending memory state
   on failure. Use a real success-returning ordered commit.
3. Load account classifications, stored rank and retained per-day CP aggregates.
   Count actual honorable/dishonorable kills by victim_type as Player::isKill
   does; honor bonuses count as CP only. Refuse unknown account or invalid date.
   Call PlanHonorSettlement per character, including existing bots with RP
   above ceiling. Catch up fully closed weeks in chronological order; no
   missing/inactive week generates decay.
4. Atomically update all changed characters' stored RP, highest rank and
   archival kill counters, delete rows strictly before archiveBefore, and move
   the shared settled_until marker to dateTop. A failed transaction advances
   nothing. A retried committed boundary pays nothing twice. Refresh all online
   objects' authoritative rank, highest rank, archived counters and retained
   CP state immediately after successful commit, before normal saves resume.
   Ensure stale login holder snapshots cannot overwrite the settled state.
5. Keep last-week standings as informational only. Continue normal PvP honor
   generation and bot BG behavior independently of RP earning and rank caps.

An existing bot over the configured rank ceiling will have current and highest
rank reduced only on activation or the relevant maintenance settlement, to
avoid using a previously higher historical rank to acquire restricted gear.
This is separate from manual gear redistribution; no equip/unequip changes.

## Tests

Run from the repository root with a standard C++17 compiler and no game assets:

    g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Isrc/game tests/honor_progression_test.cpp -o /tmp/honor-progression-test
    /tmp/honor-progression-test

The standalone tests exercise conversion, caps, zero-honor weeks, eligibility,
bot/human policy, simulated progression, literal prefix matching, leap years
and year rollover, half-open maintenance windows, multi-week offline catch-up,
retained CP on restart, idempotent RP payment and exact-once HK archival in the
pure planner. The marker contract is modeled in memory, **not** validated
against a real MariaDB transaction here.

Before the new mode can ship, confirm full ARM64 compilation, transactional
failure/retry and stale-save/login behavior on a scratch database, maintenance
with online autonomous bots and pending kills, offline catch-up and restarts,
legacy cutover report, no ordinary HK loss/duplication, rank/UI persistence,
and unchanged bot BG queues. No production database or game client is required
for initial isolated integration tests.
