# Activity-based honor progression — integration candidate

This branch includes the population-independent policy, calendar fixes, and
the server-side weekly settlement adapter. The mode is **opt-in and requires
explicit database cutover**. It is an integration candidate, not yet validated
by a full core build or real MariaDB/server run. No live database operation,
merge, or deployment is part of this branch's development.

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

## Findings in the original runtime code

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
  The calendar fix corrects those range/date calculations without changing the stored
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

With activity mode enabled, the runtime bypasses legacy RP distribution and
preview arithmetic. The legacy mode remains available for databases which
have not been opted into activity progression; its historical non-calendar
rank-accounting issues are not repaired by this change.

## Configuration and database cutover

The following opt-in, restart-only settings are implemented in mangosd.conf:

    Honor.Progression.Enabled = 0
    Honor.Progression.RPPerHonor = 0.5
    Honor.Progression.PlayerWeeklyCap = 6000
    Honor.Progression.BotWeeklyCap = 5000
    Honor.Progression.PlayerDecay = 0.05
    Honor.Progression.PlayerDecayEarnedCap = 0.5
    Honor.Progression.BotDecay = 0.20
    Honor.Progression.BotMaxRank = 11
    Honor.Progression.BotAccountPrefix = RNDBOT

The loader validates finite rates, caps, rank and a nonempty reserved
account prefix. Human and bot ownership comes from persistent realmd account
usernames, not whether a character is under AI control. MinHonorKills and
MaintenanceDay are restart-only while the activity mode is enabled. The
configured MaintenanceDay must match the durable marker.

### Before first activation

1. Stop the server gracefully and make a verified backup of the character DB.
   The known-good image alone is not a sufficient rollback after settlement:
   the legacy implementation would treat already-paid retained CP as a preview
   and could pay it again. Restore the pre-cutover character backup if reverting
   to the legacy binary; reconcile any intervening gameplay separately.
2. Inspect a read-only report of retained dated honor and stored RP. In standard
   legacy semantics, the most recent completed retained week is unpaid in
   stored RP. Do not assume this if maintenance was manually run or a DK
   penalty baked a legacy preview into stored RP. Never recreate missing honor.
3. Apply the additive `sql/custom/activity_honor_progression.sql` to the
   characters database (creates the singleton table but does not initialize a
   marker). After reviewing the cutover data, explicitly insert its one row.
   For an unpaid retained history and Wednesday maintenance:

       INSERT INTO honor_progression_state (id, settled_until, maintenance_day)
       VALUES (1, 0, 3);

   Zero intentionally authorizes settlement of any retained completed weeks.
   If inspection establishes the retained completed weeks were already paid,
   use the verified exclusive paid boundary instead. Do not use REPLACE,
   UPSERT, or reset an existing marker. The migration is MariaDB/MySQL only;
   characters, character_honor_cp and honor_progression_state must use InnoDB.
4. Set Honor.Progression.Enabled = 1, verify the reserved bot account prefix
   matches Playerbots and restart. Initialization settles any completed
   unpaid CP before logins, even if the legacy scheduler is not due.
   If current data is ambiguous, do not initialize the marker or enable
   the mode until the discrepancy is reviewed.

### Runtime settlement

1. After map workers join, drain earlier asynchronous character writes using
   the synchronous FIFO barrier. This guarantees ordering, not successful
   execution of every previously queued legacy write.
2. Snapshot all registered live players (including autonomous and teleporting
   players): replace their complete retained CP rows and write the authoritative
   in-memory rank metadata in one ordered transaction. This recovers pending
   honor not yet saved and is safe to repeat. Do not mark CP saved until
   commit; retry the complete snapshot if the COMMIT result is ambiguous.
   Activity-mode ordinary saves with new CP use the same idempotent snapshot
   and ordered commit. Failed ordinary saves retain the pending CP for retry.
   As with the original server, a process failure or disconnect before a
   successful character save can still lose unsaved gameplay.
3. Read persistent account classifications and character ledgers; aggregate
   honor by day using actual player/unit victim types for kill eligibility.
   Unknown accounts with rank or completed honor, invalid dates and orphaned
   honor are settlement errors, not reasons to skip or erase data silently.
   Call PlanHonorSettlement, processing only completed unpaid weeks.
4. Atomically update changed ranks and lifetime kills, delete rows strictly
   before the preceding completed week, and update the singleton exclusive
   marker. This assumes a single world-server writer to that character DB;
   don't modify marker or honor rows out of band while the server is running.
   The scheduler is advanced only after a confirmed settlement. Reread the
   marker after an attempted transaction (including failed COMMIT responses).
   If it indicates the boundary committed, apply exactly that committed
   plan to online objects; if it indicates the old boundary, retry later.
   If outcome is unknowable, fail-stop without running stale character saves.
5. Immediately refresh online current/highest rank, archived HK/DK and retained
   CP from the committed plan before returning to the world loop. In activity
   mode login uses a fresh joined honor query rather than the async login
   holder's potentially pre-settlement honor snapshot. Last-week standings are
   informational only; DKs spend authoritative stored RP. Queues and ordinary
   honor generation are unchanged.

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
pure planner. The SQL worker primitives also have an independent test:

    g++ -std=c++17 -Wall -Wextra -Werror -pedantic -pthread -Isrc/shared tests/sql_operation_control_test.cpp -o /tmp/sql-operation-test
    /tmp/sql-operation-test

The settlement adapter can be compiled against an isolated SQLite fixture
(requires SQLite development headers and library; the fixture stubs core
objects, MySQL metadata queries, and the online snapshot interface):

    g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Itests/activity_honor_fixture -Isrc/game tests/activity_honor_db_test.cpp src/game/Tools/ActivityHonorMgr.cpp -lsqlite3 -o /tmp/activity-honor-db-test
    /tmp/activity-honor-db-test

This exercises the actual adapter's SQL transaction sequence, failure at the
marker after earlier writes, rollback, ambiguous COMMIT acknowledgement,
online refresh, retained CP, repeat settlement, restart marker reload, and
year rollover against scratch rows. It does not exercise the full Player or
World binary, the MariaDB driver, or real thread/login scheduling.

**Required before deployment:** full ARM64 core/server compile; real MariaDB
scratch cutover and transactional rollback/retry; stale-save/login behavior;
online bots and pending kills; logout/relogin persistence; offline catch-up;
no ordinary HK loss/duplication; rank/UI persistence; unchanged bot BG queues.
Do not enable or deploy merely because standalone tests pass.
