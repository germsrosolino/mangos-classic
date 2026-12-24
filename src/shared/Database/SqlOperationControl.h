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

#ifndef MANGOS_SQL_OPERATION_CONTROL_H
#define MANGOS_SQL_OPERATION_CONTROL_H

#include <exception>
#include <future>
#include <memory>
#include <utility>

// The synchronization result is delivered directly by the DB worker, not
// via the world thread's query callback queue. A null operation is a barrier.
// Kept independent of the database driver so failure paths can be unit tested.
template <typename Operation, typename Connection>
class SqlWaitableOperation final : public Operation
{
    public:
        explicit SqlWaitableOperation(std::unique_ptr<Operation> operation)
            : m_operation(std::move(operation)) {}

        std::future<bool> GetFuture() { return m_completion.get_future(); }

        bool Execute(Connection* connection) override
        {
            try
            {
                bool const success = !m_operation || m_operation->Execute(connection);
                m_completion.set_value(success);
                return success;
            }
            catch (...)
            {
                // Wake the waiting caller even if an operation throws.
                m_completion.set_exception(std::current_exception());
                return false;
            }
        }

    private:
        std::unique_ptr<Operation> m_operation;
        std::promise<bool> m_completion;
};

// The caller must hold the connection lock across this whole function.
// Never execute statements or COMMIT if BEGIN fails. A failed statement or
// COMMIT gets a best-effort rollback; a lost connection during COMMIT can
// still make the durable outcome ambiguous, so callers must not blindly retry.
template <typename Connection, typename ExecuteStatements>
bool ExecuteSqlTransaction(Connection& connection, ExecuteStatements executeStatements)
{
    if (!connection.BeginTransaction())
        return false;

    try
    {
        if (executeStatements() && connection.CommitTransaction())
            return true;
    }
    catch (...)
    {
        try
        {
            connection.RollbackTransaction();
        }
        catch (...)
        {
            // Preserve the original exception for the waiting caller.
        }
        throw;
    }

    connection.RollbackTransaction();
    return false;
}

#endif
