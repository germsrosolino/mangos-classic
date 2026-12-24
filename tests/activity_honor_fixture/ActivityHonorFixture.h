#ifndef TEST_ACTIVITY_HONOR_FIXTURE_H
#define TEST_ACTIVITY_HONOR_FIXTURE_H

// Minimal core API stand-ins for exercising the actual settlement adapter
// against a disposable SQLite database. Not a full server or MySQL driver test.
#include <sqlite3.h>
#include <algorithm>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <cstdint>

using uint32 = std::uint32_t;
using uint64 = std::uint64_t;

constexpr unsigned NEGATIVE_HONOR_RANK_COUNT = 4;
constexpr unsigned HONOR_RANK_COUNT = 19;
constexpr unsigned HONORABLE = 1, DISHONORABLE = 2;
constexpr unsigned TYPEID_UNIT = 3, TYPEID_PLAYER = 4;

struct Field
{
    std::string value;
    uint32 GetUInt32() const { return uint32(std::strtoul(value.c_str(), nullptr, 10)); }
    uint64 GetUInt64() const { return std::strtoull(value.c_str(), nullptr, 10); }
    float GetFloat() const { return std::strtof(value.c_str(), nullptr); }
    char const* GetString() const { return value.c_str(); }
};

struct QueryResult
{
    std::vector<std::vector<Field>> rows;
    std::size_t cursor = 0;
    uint64 GetRowCount() const { return rows.size(); }
    Field* Fetch() { return rows.at(cursor).data(); }
    bool NextRow() { return ++cursor < rows.size(); }
};

struct FixtureDb
{
    sqlite3* db = nullptr;
    std::vector<std::string> queued;
    bool inTransaction = false;
    bool failSettlement = false;
    bool loseSettlementAck = false;

    FixtureDb() { assert(sqlite3_open(":memory:", &db) == SQLITE_OK); }
    ~FixtureDb() { sqlite3_close(db); }

    bool Run(char const* sql)
    {
        return sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
    }

    std::unique_ptr<QueryResult> Query(char const* sql)
    {
        std::string q = sql;
        // Only the initial engine/schema inspection is MySQL-specific.
        if (q.find("information_schema.tables") != std::string::npos)
            q = q.find("engine='InnoDB'") != std::string::npos
                ? "SELECT 3" : "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='honor_progression_state'";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, q.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
            return nullptr;
        auto result = std::make_unique<QueryResult>();
        int rc;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW)
        {
            std::vector<Field> row;
            for (int i = 0; i < sqlite3_column_count(stmt); ++i)
            {
                auto* t = sqlite3_column_text(stmt, i);
                row.push_back({t ? reinterpret_cast<char const*>(t) : ""});
            }
            result->rows.push_back(std::move(row));
        }
        sqlite3_finalize(stmt);
        return rc == SQLITE_DONE && !result->rows.empty() ? std::move(result) : nullptr;
    }

    std::unique_ptr<QueryResult> PQuery(char const* format, ...)
    {
        char sql[32768];
        va_list args;
        va_start(args, format);
        int size = std::vsnprintf(sql, sizeof(sql), format, args);
        va_end(args);
        return size >= 0 && std::size_t(size) < sizeof(sql) ? Query(sql) : nullptr;
    }

    bool PExecute(char const* format, ...)
    {
        char sql[32768];
        va_list args;
        va_start(args, format);
        int size = std::vsnprintf(sql, sizeof(sql), format, args);
        va_end(args);
        if (size < 0 || std::size_t(size) >= sizeof(sql))
            return false;
        if (!inTransaction)
            return Run(sql);
        queued.emplace_back(sql);
        return true;
    }

    bool WaitForAsyncWrites() const { return !inTransaction; }
    bool BeginTransaction() { assert(!inTransaction); inTransaction = true; return true; }
    bool RollbackTransaction() { queued.clear(); inTransaction = false; return true; }

    bool CommitTransactionOrdered()
    {
        assert(inTransaction);
        bool settlement = false;
        for (auto const& q : queued)
            if (q.find("UPDATE honor_progression_state") != std::string::npos)
                settlement = true;
        assert(Run("BEGIN"));
        for (auto const& q : queued)
        {
            // Fail after earlier UPDATE/DELETE statements, immediately before
            // the marker, to prove the whole settlement is rolled back.
            if (settlement && failSettlement && q.find("UPDATE honor_progression_state") != std::string::npos)
            {
                failSettlement = false;
                assert(Run("ROLLBACK"));
                RollbackTransaction();
                return false;
            }
            if (!Run(q.c_str()))
            {
                assert(Run("ROLLBACK"));
                RollbackTransaction();
                return false;
            }
        }
        assert(Run("COMMIT"));
        RollbackTransaction();
        if (settlement && loseSettlementAck)
        {
            loseSettlementAck = false;
            return false;
        }
        return true;
    }

    uint32 Scalar(char const* sql) { auto q = Query(sql); assert(q); return q->Fetch()[0].GetUInt32(); }
};

inline FixtureDb CharacterDatabase, LoginDatabase;
struct FixtureConfig
{
    bool active = false;
    bool GetBoolDefault(char const*, bool) const { return active; }
    float GetFloatDefault(char const*, float v) const { return v; }
    int GetIntDefault(char const*, int v) const { return v; }
    std::string GetStringDefault(char const*, char const* v) const { return v; }
};
inline FixtureConfig sConfig;

struct FixtureLog
{
    template<class ...Args> void outError(char const* fmt, Args... args) { std::fprintf(stderr, fmt, args...); std::fputc('\n', stderr); }
    template<class ...Args> void outString(char const* fmt, Args... args) { std::printf(fmt, args...); std::putchar('\n'); }
};
inline FixtureLog sLog;

struct WorldSession { uint32 account; uint32 GetAccountId() const { return account; } };
struct HonorRankInfo { unsigned rank; };

struct FixtureCP { uint32 victimType, victim, date, type; double honor; };
struct Player
{
    uint32 guid;
    WorldSession session;
    float rp;
    unsigned highest;
    uint32 hk, dk;
    std::vector<FixtureCP> cp;
    bool snapshotSaved = false, refreshed = false;

    uint32 GetGUIDLow() const { return guid; }
    WorldSession* GetSession() { return &session; }
    float GetStoredHonor() const { return rp; }
    HonorRankInfo GetHonorHighestRankInfo() const { return {highest}; }
    uint32 GetHonorStoredKills(bool honorable) const { return honorable ? hk : dk; }

    bool QueueActivityHonorSnapshot() const
    {
        bool ok = CharacterDatabase.PExecute("UPDATE characters SET stored_honor_rating=%.9g,honor_highest_rank=%u,stored_honorable_kills=%u,stored_dishonorable_kills=%u WHERE guid=%u",
            double(rp), highest, hk, dk, guid) &&
            CharacterDatabase.PExecute("DELETE FROM character_honor_cp WHERE guid=%u", guid);
        for (auto const& row : cp)
            ok = ok && CharacterDatabase.PExecute(
                "INSERT INTO character_honor_cp VALUES (%u,%u,%u,%.9g,%u,%u)",
                guid,row.victimType,row.victim,row.honor,row.date,row.type);
        return ok;
    }
    void MarkActivityHonorSnapshotSaved() { snapshotSaved = true; }
    void ApplyActivityHonorSettlement(float newRP, uint32 rank, uint32 newHK, uint32 newDK, uint32 archiveBefore)
    {
        rp = newRP; highest = rank; hk = newHK; dk = newDK;
        cp.erase(std::remove_if(cp.begin(), cp.end(), [archiveBefore](FixtureCP const& row) { return row.date < archiveBefore; }), cp.end());
        refreshed = true;
    }
    void UpdateHonor() {}
};

template<class T> struct HashMapHolder
{
    using ReadGuard = std::lock_guard<std::mutex>;
    static std::mutex& GetLock() { static std::mutex m; return m; }
};
struct FixtureAccessor
{
    std::map<uint32, Player*> players;
    auto& GetPlayers() { return players; }
};
inline FixtureAccessor sObjectAccessor;
struct FixtureObjectMgr { void LoadStandingList() {} };
inline FixtureObjectMgr sObjectMgr;

#endif
