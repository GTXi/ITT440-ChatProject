-- ITT440 Group Project: Docker Chat Application
-- Database initialisation script

CREATE DATABASE IF NOT EXISTS chatdb;
USE chatdb;

-- Required table per project spec: user, points, datetime_stamp
CREATE TABLE IF NOT EXISTS socket_stats (
    id            INT AUTO_INCREMENT PRIMARY KEY,
    user          VARCHAR(64)  NOT NULL UNIQUE,
    points        INT          NOT NULL DEFAULT 0,
    datetime_stamp DATETIME    NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP
);

-- Seed initial rows so servers can UPDATE instead of INSERT on first run
INSERT INTO socket_stats (user, points, datetime_stamp) VALUES
    ('python_server', 0, NOW()),
    ('c_server',      0, NOW())
ON DUPLICATE KEY UPDATE user = user;

-- Chat messages table (used by the web chat UI)
CREATE TABLE IF NOT EXISTS chat_messages (
    id         INT AUTO_INCREMENT PRIMARY KEY,
    username   VARCHAR(64)  NOT NULL,
    message    TEXT         NOT NULL,
    created_at DATETIME     NOT NULL DEFAULT CURRENT_TIMESTAMP
);

-- Grant app user
CREATE USER IF NOT EXISTS 'appuser'@'%' IDENTIFIED BY 'apppass';
GRANT ALL PRIVILEGES ON chatdb.* TO 'appuser'@'%';
FLUSH PRIVILEGES;
