USE capstone_db;

-- Keep existing sensor_readings and hatch_events tables unchanged.
CREATE TABLE IF NOT EXISTS hatch_commands (
    id INT AUTO_INCREMENT PRIMARY KEY,
    command VARCHAR(5) NOT NULL,
    status VARCHAR(12) NOT NULL DEFAULT 'QUEUED',
    requested_at DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP,
    completed_at DATETIME NULL,
    error_message VARCHAR(255) NULL
);
