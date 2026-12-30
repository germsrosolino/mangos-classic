/*
 * This file is part of the CMaNGOS Project. See AUTHORS file for Copyright information
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "Database/SqlOperationControl.h"

#include <cassert>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

struct FakeConnection
{
    std::vector<std::string> events;
    bool beginSucceeds = true;
    bool commitSucceeds = true;
    bool rollbackThrows = false;

    bool BeginTransaction()
    {
        events.push_back("begin");
        return beginSucceeds;
    }

    bool CommitTransaction()
    {
        events.push_back("commit");
        return commitSucceeds;
    }

    bool RollbackTransaction()
    {
        events.push_back("rollback");
        if (rollbackThrows)
            throw std::runtime_error("rollback threw");
        return true;
    }
};

struct FakeOperation
{
    virtual ~FakeOperation() = default;
    virtual bool Execute(FakeConnection* connection) = 0;
};

class FakeWrite : public FakeOperation
{
    public:
        FakeWrite(std::string name, bool success = true, bool throws = false)
            : m_name(std::move(name)), m_success(success), m_throws(throws) {}

        bool Execute(FakeConnection* connection) override
        {
            connection->events.push_back(m_name);
            if (m_throws)
                throw std::runtime_error("operation threw");
            return m_success;
        }
    private:
        std::string m_name;
        bool m_success;
        bool m_throws;
};

int main()
{
    FakeConnection connection;
    auto statements = [&connection]()
    {
        connection.events.push_back("statement");
        return true;
    };

    assert(ExecuteSqlTransaction(connection, statements));
    assert((connection.events == std::vector<std::string>{"begin", "statement", "commit"}));

    connection.events.clear();
    connection.beginSucceeds = false;
    assert(!ExecuteSqlTransaction(connection, statements));
    assert((connection.events == std::vector<std::string>{"begin"}));

    connection.events.clear();
    connection.beginSucceeds = true;
    assert(!ExecuteSqlTransaction(connection, [&connection]()
    {
        connection.events.push_back("statement");
        return false;
    }));
    assert((connection.events == std::vector<std::string>{"begin", "statement", "rollback"}));

    connection.events.clear();
    connection.commitSucceeds = false;
    assert(!ExecuteSqlTransaction(connection, statements));
    assert((connection.events == std::vector<std::string>{"begin", "statement", "commit", "rollback"}));

    connection.events.clear();
    connection.commitSucceeds = true;
    connection.rollbackThrows = true;
    bool caughtOriginal = false;
    try
    {
        ExecuteSqlTransaction(connection, [&connection]() -> bool
        {
            connection.events.push_back("statement");
            throw std::runtime_error("statement threw");
        });
    }
    catch (std::runtime_error const& error)
    {
        caughtOriginal = std::string(error.what()) == "statement threw";
    }
    assert(caughtOriginal);
    assert((connection.events == std::vector<std::string>{"begin", "statement", "rollback"}));
    connection.rollbackThrows = false;

    // A worker executes prior operations before a null-operation barrier.
    // The future completion independently synchronizes with a waiting thread.
    using Waitable = SqlWaitableOperation<FakeOperation, FakeConnection>;
    connection.events.clear();
    Waitable barrier(nullptr);
    auto completed = barrier.GetFuture();
    assert(completed.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);
    std::thread worker([&connection, &barrier]()
    {
        FakeWrite first("prior write");
        FakeWrite second("prior failed write", false);
        assert(first.Execute(&connection));
        assert(!second.Execute(&connection));
        assert(barrier.Execute(&connection));
    });
    assert(completed.get());
    // The barrier reports ordering/completion, not the earlier writes' success.
    assert((connection.events == std::vector<std::string>{"prior write", "prior failed write"}));
    worker.join();

    connection.events.clear();
    Waitable failed(std::make_unique<FakeWrite>("failed ordered write", false));
    completed = failed.GetFuture();
    assert(!failed.Execute(&connection));
    assert(!completed.get());
    assert((connection.events == std::vector<std::string>{"failed ordered write"}));

    connection.events.clear();
    Waitable success(std::make_unique<FakeWrite>("successful ordered write"));
    completed = success.GetFuture();
    assert(success.Execute(&connection));
    assert(completed.get());
    assert((connection.events == std::vector<std::string>{"successful ordered write"}));

    Waitable throwing(std::make_unique<FakeWrite>("throwing ordered write", true, true));
    completed = throwing.GetFuture();
    assert(!throwing.Execute(&connection)); // Worker receives false, waiter receives exception.
    caughtOriginal = false;
    try
    {
        (void)completed.get();
    }
    catch (std::runtime_error const& error)
    {
        caughtOriginal = std::string(error.what()) == "operation threw";
    }
    assert(caughtOriginal);

    // An abandoned request cannot leave its future waiting indefinitely.
    {
        Waitable abandoned(nullptr);
        completed = abandoned.GetFuture();
    }
    bool caughtAbandoned = false;
    try
    {
        (void)completed.get();
    }
    catch (std::future_error const& error)
    {
        caughtAbandoned = error.code() == std::make_error_code(std::future_errc::broken_promise);
    }
    assert(caughtAbandoned);

    std::cout << "SQL transaction execution and waitable-operation tests passed.\n";
}
