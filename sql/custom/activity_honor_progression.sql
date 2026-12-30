-- Optional, additive MariaDB/MySQL migration. Run against the characters
-- database with the server stopped and a verified pre-cutover backup.
-- This does NOT activate or reset the payment marker. See
-- docs/activity-honor-progression.md before inserting the singleton row.
CREATE TABLE IF NOT EXISTS honor_progression_state (
    id TINYINT UNSIGNED NOT NULL,
    settled_until INT UNSIGNED NOT NULL,
    maintenance_day TINYINT UNSIGNED NOT NULL,
    PRIMARY KEY (id)
) ENGINE=InnoDB;

-- AFTER auditing any retained completed-week honor and deciding it is unpaid,
-- explicitly initialize the singleton once. Example: Wednesday (3).
-- Match the actual server's MaintenanceDay setting. Never replace an existing
-- row or reset settled_until on a database which has already paid activity RP.
-- INSERT INTO honor_progression_state (id, settled_until, maintenance_day)
-- VALUES (1, 0, 3);
