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

#include "Database/SqlDelayThread.h"
#include "Database/SqlOperations.h"
#include "Database/SqlOperationControl.h"
#include "DatabaseEnv.h"
#include "Log/Log.h"

namespace
{
    // Reject blocking waits from any DB worker, including when the final
    // queue is processed during shutdown. Checks are thread-local.
    thread_local bool executingSqlOperations = false;

    class SqlWorkerScope
    {
        public:
            SqlWorkerScope() : m_previous(executingSqlOperations)
            {
                executingSqlOperations = true;
            }
            ~SqlWorkerScope()
            {
                executingSqlOperations = m_previous;
            }

        private:
            bool const m_previous;
    };
}

SqlDelayThread::SqlDelayThread(Database* db, SqlConnection* conn) : m_dbEngine(db), m_dbConnection(conn), m_running(true)
{
}

SqlDelayThread::~SqlDelayThread()
{
    // process all requests which might have been queued while thread was stopping
    ProcessRequests();
}

void SqlDelayThread::run()
{
    SqlWorkerScope workerScope;
#ifndef DO_POSTGRESQL
#ifndef DO_SQLITE
    mysql_thread_init();
#endif
#endif

    const uint32 loopSleepms = 10;

    const uint32 pingEveryLoop = m_dbEngine->GetPingIntervall() / loopSleepms;

    uint32 loopCounter = 0;
    while (m_running)
    {
        // if the running state gets turned off while sleeping
        // empty the queue before exiting
        MaNGOS::Thread::Sleep(loopSleepms);

        ProcessRequests();

        if ((loopCounter++) >= pingEveryLoop)
        {
            loopCounter = 0;
            m_dbEngine->Ping();
        }
    }

    // Stop may race with a request accepted before Stop acquired the queue
    // lock. Drain these requests on the worker before its DB context exits.
    ProcessRequests();

#ifndef DO_POSTGRESQL
#ifndef DO_SQLITE
    mysql_thread_end();
#endif
#endif
}

bool SqlDelayThread::DelayAndWait(std::unique_ptr<SqlOperation> operation)
{
    if (executingSqlOperations)
    {
        sLog.outError("Refusing a blocking database wait from the SQL worker.");
        return false;
    }

    auto request = std::make_unique<SqlWaitableOperation<SqlOperation, SqlConnection>>(std::move(operation));
    auto result = request->GetFuture();

    {
        std::lock_guard<std::mutex> guard(m_queueMutex);
        if (!m_running)
            return false;
        m_sqlQueue.push(std::move(request));
    }

    // Do not retain the queue lock while waiting. No timeout: a timed-out
    // transaction could still execute and commit after the caller retries it.
    // The worker signals the future directly, not a world-thread callback.
    try
    {
        return result.get();
    }
    catch (std::exception const& error)
    {
        sLog.outError("Synchronous database operation failed: %s", error.what());
    }
    catch (...)
    {
        sLog.outError("Synchronous database operation failed with an unknown exception.");
    }
    return false;
}

void SqlDelayThread::Stop()
{
    std::lock_guard<std::mutex> guard(m_queueMutex);
    m_running = false;
}

void SqlDelayThread::ProcessRequests()
{
    SqlWorkerScope workerScope;
    std::queue<std::unique_ptr<SqlOperation>> sqlQueue;

    // we need to move the contents of the queue to a local copy because executing these statements with the
    // lock in place can result in a deadlock with the world thread which calls Database::ProcessResultQueue()
    {
        std::lock_guard<std::mutex> guard(m_queueMutex);
        sqlQueue = std::move(m_sqlQueue);
    }

    while (!sqlQueue.empty())
    {
        auto const s = std::move(sqlQueue.front());
        sqlQueue.pop();
        s->Execute(m_dbConnection);
    }
}
