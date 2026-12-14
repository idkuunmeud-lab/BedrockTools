#include "ConfigManager.hpp"
#include "modules/ModuleRegistry.hpp"
#include <filesystem>
#include <fstream>
#include <pl/Logger.hpp>
#include <string_view>

namespace bedrocktools::config {

ConfigManager::~ConfigManager() {
    flush();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stopping = true;
    }
    m_condition.notify_all();
    if (m_worker.joinable()) m_worker.join();
}

std::string ConfigManager::getConfigPath() const {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_configPath.empty()) return m_configPath;
    }
    return "/sdcard/games/BedrockTools/config.json";
}

void ConfigManager::setConfigPath(const std::string& path) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_configPath = path;
}

void ConfigManager::load() {
    const std::string path = getConfigPath();
    if (!std::filesystem::exists(path)) {
        save();
        flush();
        return;
    }

    try {
        std::ifstream inFile(path);
        if (!inFile.is_open()) {
            pl::log::Logger::getOrCreate("BedrockTools").error(
                "Unable to open configuration file: {}", path);
            return;
        }

        nlohmann::json j;
        inFile >> j;
        if (!j.is_object()) {
            pl::log::Logger::getOrCreate("BedrockTools").error(
                "Configuration root is not a JSON object: {}", path);
            return;
        }

        if (!j.contains("Modules")) return;
        if (!j["Modules"].is_object()) {
            pl::log::Logger::getOrCreate("BedrockTools").error(
                "Configuration Modules entry is not an object: {}", path);
            return;
        }

        const auto& modulesObj = j["Modules"];
        for (auto* mod : ModuleRegistry::get().modules()) {
            const nlohmann::json* moduleConfig = nullptr;
            if (modulesObj.contains(mod->name)) {
                moduleConfig = &modulesObj[mod->name];
            } else if (std::string_view(mod->name) == "Hive Utils" && modulesObj.contains("AutoReQ")) {
                moduleConfig = &modulesObj["AutoReQ"];
            }

            if (!moduleConfig) continue;
            if (!moduleConfig->is_object()) {
                pl::log::Logger::getOrCreate("BedrockTools").error(
                    "Skipping invalid configuration for module '{}': expected an object", mod->name);
                continue;
            }

            try {
                mod->loadConfig(*moduleConfig);
            } catch (const std::exception& error) {
                pl::log::Logger::getOrCreate("BedrockTools").error(
                    "Failed to load configuration for module '{}': {}", mod->name, error.what());
            } catch (...) {
                pl::log::Logger::getOrCreate("BedrockTools").error(
                    "Failed to load configuration for module '{}': unknown error", mod->name);
            }
        }
    } catch (const std::exception& error) {
        // Preserve the user's existing file. Do not replace a malformed config
        // with defaults automatically; report the parse/load error instead.
        pl::log::Logger::getOrCreate("BedrockTools").error(
            "Failed to load configuration '{}': {}", path, error.what());
    } catch (...) {
        pl::log::Logger::getOrCreate("BedrockTools").error(
            "Failed to load configuration '{}': unknown error", path);
    }
}

void ConfigManager::save() {
    nlohmann::json j;

    for (auto* mod : ModuleRegistry::get().modules()) {
        nlohmann::json modJson;
        mod->saveConfig(modJson);
        j["Modules"][mod->name] = std::move(modJson);
    }

    std::string path = getConfigPath();
    std::string payload = j.dump();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopping) return;
        ensureWorkerLocked();
        m_pendingPath = std::move(path);
        m_pendingPayload = std::move(payload);
        m_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        ++m_queuedGeneration;
        m_hasPending = true;
    }
    m_condition.notify_all();
}

void ConfigManager::flush() {
    std::unique_lock<std::mutex> lock(m_mutex);
    if (!m_worker.joinable()) return;

    // A pending save may already have been picked up by the worker, making
    // m_hasPending false while the file is still being written. Wait for the
    // queued generation, not merely for the pending slot to become empty.
    const std::uint64_t targetGeneration = m_queuedGeneration;
    if (m_completedGeneration >= targetGeneration) {
        if (!m_lastWriteSucceeded) {
            pl::log::Logger::getOrCreate("BedrockTools").error(
                "Configuration flush completed, but the latest write failed");
        }
        return;
    }

    if (m_hasPending) m_deadline = std::chrono::steady_clock::now();
    m_condition.notify_all();
    m_condition.wait(lock, [&] {
        return m_completedGeneration >= targetGeneration || m_stopping;
    });
    if (m_completedGeneration >= targetGeneration && !m_lastWriteSucceeded) {
        pl::log::Logger::getOrCreate("BedrockTools").error(
            "Configuration flush completed, but the latest write failed");
    }
}

void ConfigManager::ensureWorkerLocked() {
    if (!m_worker.joinable()) m_worker = std::thread(&ConfigManager::workerLoop, this);
}

void ConfigManager::workerLoop() {
    std::unique_lock<std::mutex> lock(m_mutex);
    while (true) {
        m_condition.wait(lock, [&] { return m_stopping || m_hasPending; });
        if (m_stopping && !m_hasPending) break;

        const std::uint64_t generation = m_queuedGeneration;
        const auto deadline = m_deadline;
        if (!m_stopping && m_condition.wait_until(lock, deadline, [&] {
            return m_stopping || m_queuedGeneration != generation || m_deadline != deadline;
        }) && !m_stopping) {
            continue;
        }

        // If shutdown begins with a pending save, write it immediately rather
        // than repeatedly restarting the debounce wait.
        std::string path = std::move(m_pendingPath);
        std::string payload = std::move(m_pendingPayload);
        m_hasPending = false;
        lock.unlock();
        const bool writeSucceeded = writePayload(path, payload);
        lock.lock();
        m_lastWriteSucceeded = writeSucceeded;
        if (m_completedGeneration < generation) m_completedGeneration = generation;
        m_condition.notify_all();
    }
}

bool ConfigManager::writePayload(const std::string& pathValue, const std::string& payload) {
    const std::filesystem::path path(pathValue);
    std::filesystem::path tempPath = path;
    tempPath += ".tmp";

    try {
        if (!path.parent_path().empty()) {
            std::filesystem::create_directories(path.parent_path());
        }

        {
            std::ofstream outFile(tempPath, std::ios::binary | std::ios::trunc);
            if (!outFile.is_open()) {
                pl::log::Logger::getOrCreate("BedrockTools").error(
                    "Unable to open temporary configuration file: {}", tempPath.string());
                return false;
            }

            outFile.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            outFile.flush();
            if (!outFile) {
                pl::log::Logger::getOrCreate("BedrockTools").error(
                    "Failed writing temporary configuration file: {}", tempPath.string());
                outFile.close();
                std::error_code removeError;
                std::filesystem::remove(tempPath, removeError);
                return false;
            }
        }

        // The temporary file is in the same directory, so Android's POSIX
        // rename replaces the destination atomically. Never delete the old
        // config as a fallback: a failed second rename could otherwise lose it.
        std::error_code renameError;
        std::filesystem::rename(tempPath, path, renameError);
        if (renameError) {
            pl::log::Logger::getOrCreate("BedrockTools").error(
                "Unable to atomically replace configuration '{}': {}",
                path.string(), renameError.message());
            std::error_code removeError;
            std::filesystem::remove(tempPath, removeError);
            return false;
        }
        return true;
    } catch (const std::exception& error) {
        pl::log::Logger::getOrCreate("BedrockTools").error(
            "Failed to save configuration '{}': {}", path.string(), error.what());
        std::error_code removeError;
        std::filesystem::remove(tempPath, removeError);
        return false;
    } catch (...) {
        pl::log::Logger::getOrCreate("BedrockTools").error(
            "Failed to save configuration '{}': unknown error", path.string());
        std::error_code removeError;
        std::filesystem::remove(tempPath, removeError);
        return false;
    }
}

}
