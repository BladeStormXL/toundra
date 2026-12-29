#include "engine/core/streaming/Manifests.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include "engine/core/streaming/Streaming.h"
#include "engine/core/files/File.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/text/Path.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Time.h"

const char* Toundra::Streaming::s_httpPrefix = "http://";

const char* Toundra::Streaming::s_filePrefix = "file://";

Toundra::Streaming::ManifestInfo* Toundra::Streaming::ManifestInfo::s_instance;

static Toundra::Streaming::Manifests::ServerItem s_serverItem;

bool Toundra::Streaming::Manifests::ManifestItem::HandleTag(const char* tag, const char* value) {
    return false;
}

bool Toundra::Streaming::SplitLine(char* line, char** value, char** tag, int32_t* length) {
    if (!*line) {
        return false;
    }

    *tag = nullptr;
    *value = line;

    char* cursor = line;

    while (*cursor) {
        char c = *cursor;

        if (c == '=') {
            *cursor = '\0';
            *tag = line;
            *value = cursor + 1;
        } else if (c == '\r' || c == '\n') {
            while (*cursor == '\r' || *cursor == '\n') {
                *cursor++ = '\0';
            }

            *length = cursor - line;
            return true;
        }

        cursor++;
    }

    *length = cursor - line;
    return true;
}

bool STORMAPI Toundra::Streaming::ManifestInfo::GetItemTag(char* line, char** value, char** tag, int32_t* length) {
    if (!*line) {
        return false;
    }

    *tag = nullptr;
    *value = line;

    char* cursor = line;

    while (*cursor) {
        char c = *cursor;

        if (c == '=') {
            *cursor = '\0';
            *tag = line;
            *value = cursor + 1;
        } else if (c == '\r' || c == '\n') {
            while (*cursor == '\r' || *cursor == '\n') {
                *cursor++ = '\0';
            }

            *length = cursor - line;
            return true;
        }

        cursor++;
    }

    *length = cursor - line;
    return false;
}

bool Toundra::Streaming::Manifests::TransportItem::HandleTag(const char* tag, const char* value) {
    if (!tag) {
        return false;
    }

    if (!_stricmp(tag, "md5size")) {
        this->m_md5Size = atol(value);
        return true;
    }

    if (_stricmp(tag, "splitsize")) {
        return false;
    }

    this->m_splitSize = atol(value);
    return true;
}

Toundra::Time::Timestamp Toundra::Streaming::Manifests::TimeslotItem::ParseTimestamp(const char* time) {
    Toundra::Time::TimeRec rec;
    memset(&rec.second, 0, 16);
    rec.day = 1;
    rec.month = 1;
    rec.year = 2000;

    int32_t hour;
    int32_t minute;
    sscanf(time, "%d:%d", &hour, &minute);

    rec.hour = hour;
    rec.minute = minute;

    return Toundra::Time::MakeTime(rec);
}

char* STORMAPI Toundra::Streaming::TrimLine(char* line) {
    char* start = line;

    if (!*start) {
        return start;
    }

    uint32_t length = strlen(line);

    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
        start++;
        length--;

        if (!*start) {
            break;
        }
    }

    for (char* end = &start[length]; *end; *end-- = '\0') {
        char c = *end;

        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            break;
        }
    }

    return start;
}

bool Toundra::Streaming::Manifests::TimeslotItem::HandleTag(const char* tag, const char* value) {
    if (!tag) {
        return false;
    }

    if (!_stricmp(tag, "starttime")) {
        this->m_startTime = ParseTimestamp(value);
        return true;
    }

    if (!_stricmp(tag, "endtime")) {
        this->m_endTime = ParseTimestamp(value);
        return true;
    }

    if (_stricmp(tag, "usage")) {
        return false;
    }

    this->m_usage = atol(value);
    return true;
}

Toundra::Streaming::Manifests::ManifestItem::~ManifestItem() = default;

Toundra::Streaming::Manifests::ParameterItem::~ParameterItem() = default;

Toundra::Streaming::Manifests::ParameterItem::ParameterItem() = default;

int32_t Toundra::Streaming::Manifests::ServerItem::GetUsage(Toundra::Time::Timestamp time) {
    int32_t usage = 0;

    for (std::vector<UsageSlot>::iterator it = this->m_usageSlots.begin(); it != this->m_usageSlots.end(); ++it) {
        if (it->m_time > time || !this->m_active) {
            break;
        }

        usage = it->m_usage;
    }

    return usage;
}

bool Toundra::Streaming::FileManifest::SplitItem(char* line, MANIFEST_ITEM* item) {
    char* field = line;

    if (!*line) {
        return false;
    }

    uint32_t index = 0;
    char* cursor = field;

    do {
        if (*cursor == ';') {
            do {
                *cursor++ = '\0';
            } while (*cursor == ';');

            switch (index) {
                case 0: {
                    char absolute[260];
                    Toundra::File::MakeAbsolutePath(field, absolute, 260, false);

                    char normalized[260];
                    char* dst = normalized;
                    const char* src = absolute;
                    uint32_t left = 260;

                    while (true) {
                        char c = *src++;
                        left--;

                        if (!c) {
                            *dst = '\0';
                            break;
                        }

                        *dst++ = c == '/' ? '\\' : c;

                        if (!left) {
                            dst[-1] = '\0';
                            break;
                        }
                    }

                    item->m_absolutePath.assign(normalized, strlen(normalized));
                    item->m_path.assign(field, strlen(field));
                    break;
                }

                case 1:
                    item->m_size = _atoi64(field);
                    break;

                case 2:
                    item->m_fileVersion.assign(field, strlen(field));
                    break;

                case 3:
                    item->m_flags = atol(field);
                    break;
            }

            index++;
            field = cursor;
        }

        cursor++;
    } while (*cursor);

    if (index == 3) {
        item->m_flags = atol(field);
    }

    return true;
}

bool Toundra::Streaming::SourceManifest::SplitItem(char* line, MANIFEST_ITEM* item) {
    char* field = line;

    if (!*line) {
        return false;
    }

    uint32_t index = 0;
    char* cursor = field;

    do {
        if (*cursor == ';') {
            do {
                *cursor++ = '\0';
            } while (*cursor == ';');

            if (index == 0) {
                item->m_name.assign(field, strlen(field));
            } else if (index == 1) {
                item->m_path.assign(field, strlen(field));
            }

            index++;
            field = cursor;
        }

        cursor++;
    } while (*cursor);

    if (index == 1) {
        item->m_path.assign(field, strlen(field));
    }

    return true;
}

bool Toundra::Streaming::Manifests::ServerPathItem::HandleTag(const char* tag, const char* value) {
    if (!tag || _stricmp(tag, "path")) {
        return false;
    }

    this->m_path = std::string(value);
    return true;
}

bool Toundra::Streaming::Manifests::ParameterItem::HandleTag(const char* tag, const char* value) {
    if (!tag || _stricmp(tag, "value")) {
        return false;
    }

    this->m_value = std::string(value);
    return true;
}

bool Toundra::Streaming::FileManifest::SplitServerItem(char* line, std::string& base, std::string& path) {
    if (!*line) {
        return false;
    }

    uint32_t prefixLength;

    if (s_httpPrefix && !_strnicmp(s_httpPrefix, line, strlen(s_httpPrefix))) {
        prefixLength = s_httpPrefix ? strlen(s_httpPrefix) : 0;
    } else if (s_filePrefix && !_strnicmp(s_filePrefix, line, strlen(s_filePrefix))) {
        prefixLength = s_filePrefix ? strlen(s_filePrefix) : 0;
    } else {
        return false;
    }

    char* cursor = &line[prefixLength];

    if (!*cursor) {
        return false;
    }

    while (*cursor != '/') {
        if (!*++cursor) {
            return false;
        }
    }

    for (; *cursor == '/'; cursor++) {
        *cursor = '\0';
    }

    base.assign(line, strlen(line));
    base.append("/", 1);
    path.assign(cursor, strlen(cursor));

    return true;
}

std::string Toundra::Streaming::Manifests::FileItem::GetRemotePath() {
    return this->m_path + this->m_fileName;
}

Toundra::Streaming::Manifests::ServerItem::~ServerItem() = default;

Toundra::Streaming::Manifests::FileItem::FileItem() = default;

Toundra::Streaming::Manifests::FileItem::~FileItem() = default;

Toundra::Streaming::Manifests::ServerItem::ServerItem() {
    UsageSlot slot;
    slot.m_time = TimeslotItem::ParseTimestamp("0:00");
    slot.m_usage = 100;
    this->m_usageSlots.push_back(slot);

    this->m_uses = 0;
    this->m_canDeactivate = 0;
    this->m_maxRetry = 5;
    this->m_active = true;
}

void Toundra::Streaming::Manifests::ServerItem::InsertUsageSlot(UsageSlot& slot, Toundra::Time::Timestamp end) {
    UsageSlot* endSlot = nullptr;
    std::vector<UsageSlot>::iterator it = this->m_usageSlots.begin();

    while (it != this->m_usageSlots.end()) {
        if (endSlot) {
            if (it->m_time > endSlot->m_time) {
                break;
            }

            if (&*it == endSlot) {
                ++it;
            } else {
                endSlot->m_usage = it->m_usage;
                it = this->m_usageSlots.erase(it);
            }
        } else {
            if (slot.m_time > it->m_time) {
                ++it;
                continue;
            }

            it = this->m_usageSlots.insert(it, slot);
            ++it;
            endSlot = &*it;
            it->m_time = end;
        }
    }

    if (!endSlot) {
        this->m_usageSlots.push_back(slot);

        if (end) {
            UsageSlot endUsage;
            endUsage.m_time = end;
            endUsage.m_usage = 100;
            this->m_usageSlots.push_back(endUsage);
        }
    }
}

void Toundra::Streaming::Manifests::ServerItem::InsertTimeslot(TimeslotItem* timeslot) {
    UsageSlot slot;

    if (timeslot->m_startTime == timeslot->m_endTime) {
        this->m_usageSlots.clear();
        slot.m_time = TimeslotItem::ParseTimestamp("0:00");
        slot.m_usage = timeslot->m_usage;
        this->InsertUsageSlot(slot, 0);
    } else if (timeslot->m_startTime > timeslot->m_endTime) {
        slot.m_time = TimeslotItem::ParseTimestamp("0:00");
        slot.m_usage = timeslot->m_usage;
        this->InsertUsageSlot(slot, timeslot->m_endTime);
        slot.m_time = timeslot->m_startTime;
        this->InsertUsageSlot(slot, 0);
    } else {
        slot.m_time = timeslot->m_startTime;
        slot.m_usage = timeslot->m_usage;
        this->InsertUsageSlot(slot, timeslot->m_endTime);
    }
}

bool Toundra::Streaming::ManifestInfo::FinalizeManifestItems() {
    bool result = true;

    for (std::map<std::string, Manifests::FileItem>::iterator it = this->m_files.begin(); it != this->m_files.end(); ++it) {
        Manifests::FileItem& file = it->second;

        if (!file.m_size) {
            Toundra::File::CreateDirectory(it->first.c_str(), false);
            continue;
        }

        if (file.m_path.size()) {
            std::map<std::string, Manifests::ServerPathItem>::iterator path = this->m_serverPaths.find(file.m_path);

            if (path == this->m_serverPaths.end()) {
                result = false;
            } else {
                file.m_path = path->second.m_path;
            }
        }

        if (!file.m_transportItem.size()) {
            file.m_transport = nullptr;
            continue;
        }

        std::map<std::string, Manifests::TransportItem>::iterator transport = this->m_transports.find(file.m_transportItem);

        if (transport == this->m_transports.end()) {
            if (this->m_version <= 1) {
                file.m_transport = nullptr;
            } else {
                result = false;
            }
        } else {
            file.m_transport = &transport->second;
        }
    }

    for (std::map<std::string, Manifests::ServerItem>::iterator it = this->m_servers.begin(); it != this->m_servers.end(); ++it) {
        for (std::vector<std::string>::iterator id = it->second.m_timeslotIds.begin(); id != it->second.m_timeslotIds.end(); ++id) {
            std::map<std::string, Manifests::TimeslotItem>::iterator timeslot = this->m_timeslots.find(*id);

            if (timeslot == this->m_timeslots.end()) {
                result = false;
            } else {
                it->second.InsertTimeslot(&timeslot->second);
            }
        }
    }

    return result;
}

bool Toundra::Streaming::Transport::SplitItem(char* line, TRANSPORT_ITEM* item) {
    char* field = line;

    if (!*line) {
        return false;
    }

    uint32_t index = 0;
    item->m_md5Size = 0;
    item->m_splitSize = 0;

    char* cursor = field;

    if (!*cursor) {
        return true;
    }

    do {
        if (*cursor == ';') {
            do {
                *cursor++ = '\0';
            } while (*cursor == ';');

            switch (index) {
                case 0:
                    item->m_name.assign(field, strlen(field));
                    index = 1;
                    break;

                case 1:
                    item->m_md5Size = atol(field);
                    index = 2;
                    break;

                case 2:
                    item->m_splitSize = atol(field);
                    index = 3;
                    break;

                case 3:
                    index = 4;
                    break;

                case 4:
                    item->m_servers.push_back(std::string(field));
                    break;
            }

            field = cursor;
        }

        cursor++;
    } while (*cursor);

    if (index == 4) {
        item->m_servers.push_back(std::string(field));
    }

    return true;
}

bool Toundra::Streaming::Manifests::FileItem::HandleTag(const char* tag, const char* value) {
    if (tag) {
        if (!_stricmp(tag, "name")) {
            this->m_fileName = std::string(value);
            return true;
        }

        if (!_stricmp(tag, "size")) {
            this->m_size = _atoi64(value);
            return true;
        }

        if (!_stricmp(tag, "fileversion")) {
            this->m_fileVersion = std::string(value);
            return true;
        }

        if (!_stricmp(tag, "flags")) {
            this->m_flags = atol(value);
            return true;
        }
    }

    if (Toundra::String::EqualI(tag, "path")) {
        this->m_path = std::string(value);
        return true;
    }

    if (Toundra::String::EqualI(tag, "transportitem")) {
        this->m_transportItem = std::string(value);
        return true;
    }

    if (Toundra::String::EqualI(tag, "validserver")) {
        this->m_validServers.push_back(std::string(value));
        return true;
    }

    return false;
}

bool Toundra::Streaming::Manifests::ServerItem::HandleTag(const char* tag, const char* value) {
    if (tag) {
        if (!_stricmp(tag, "location")) {
            this->m_location = std::string(value);
            return true;
        }

        if (!_stricmp(tag, "timeslotid")) {
            this->m_timeslotIds.push_back(std::string(value));
            return true;
        }

        if (!_stricmp(tag, "maxretry")) {
            this->m_maxRetry = atol(value);
            return true;
        }

        if (!_stricmp(tag, "candeactivate")) {
            this->m_canDeactivate = atol(value);
            return true;
        }
    }

    return false;
}

Toundra::Streaming::Manifests::ManifestItem* Toundra::Streaming::ManifestInfo::HandleBaseTag(const char* tag, const char* value) {
    if (tag) {
        if (!_stricmp(tag, "file")) {
            Manifests::FileItem item;
            std::string name(value);
            std::string key = ResolveFilePath(name);

            this->m_files[key] = item;
            this->m_files[key].m_name = name;
            this->m_files[key].m_localPath = std::string(key);

            return &this->m_files[key];
        }

        if (!_stricmp(tag, "server")) {
            Manifests::ServerItem item;
            std::string key(value);

            this->m_servers[key] = item;
            this->m_servers[key].m_name = key;

            return &this->m_servers[key];
        }

        if (!_stricmp(tag, "serverpath")) {
            Manifests::ServerPathItem item;
            std::string key(value);

            this->m_serverPaths[key] = item;

            return &this->m_serverPaths[key];
        }

        if (!_stricmp(tag, "timeslot")) {
            Manifests::TimeslotItem item;
            std::string key(value);

            this->m_timeslots[key] = item;

            return &this->m_timeslots[key];
        }
    }

    if (Toundra::String::EqualI(tag, "transport")) {
        Manifests::TransportItem item;
        std::string key(value);

        this->m_transports[key] = item;

        return &this->m_transports[key];
    }

    if (Toundra::String::EqualI(tag, "parameter")) {
        Manifests::ParameterItem item;
        std::string key(value);

        this->m_parameters[key] = item;

        return &this->m_parameters[key];
    }

    return nullptr;
}

std::string Toundra::Streaming::ManifestInfo::GetRandomServerLocation(const std::vector<std::string>& validServers) {
    std::string names[5];
    int32_t weights[5];
    int32_t count = 0;
    int32_t total = 0;

    Toundra::Time::TimeRec rec;
    Toundra::Time::BreakTime(Toundra::Time::GetTimestamp(), rec);
    rec.year = 2000;
    rec.month = 1;
    rec.day = 1;
    rec.nanosecond = 0;
    rec.second = 0;
    Toundra::Time::Timestamp now = Toundra::Time::MakeTime(rec);

    if (validServers.size()) {
        for (std::vector<std::string>::const_iterator it = validServers.begin(); it != validServers.end(); ++it) {
            std::map<std::string, Manifests::ServerItem>::iterator server = this->m_servers.find(*it);

            if (server == this->m_servers.end()) {
                continue;
            }

            int32_t usage = server->second.GetUsage(now);

            if (usage > 0) {
                total += usage;
                names[count] = server->first;
                weights[count++] = total;
            }
        }
    } else {
        for (std::map<std::string, Manifests::ServerItem>::iterator server = this->m_servers.begin(); server != this->m_servers.end(); ++server) {
            int32_t usage = server->second.GetUsage(now);

            if (usage > 0) {
                total += usage;
                names[count] = server->first;
                weights[count++] = total;
            }
        }
    }

    if (total) {
        int32_t roll = rand() % total;

        for (int32_t i = 0; i < count; i++) {
            if (weights[i] > roll) {
                Manifests::ServerItem& server = this->m_servers[names[i]];
                server.m_uses++;
                return server.m_location;
            }
        }
    }

    return std::string("", 0);
}

Toundra::Streaming::ManifestInfo::ManifestInfo() {
    this->m_version = 0;
    srand(static_cast<uint32_t>(time(nullptr)));
}

Toundra::Streaming::ManifestInfo::~ManifestInfo() = default;

Toundra::Streaming::ManifestInfo* Toundra::Streaming::ManifestInfo::Get() {
    if (!s_instance) {
        s_instance = new ManifestInfo();
    }

    return s_instance;
}

std::string Toundra::Streaming::ManifestInfo::GetParameter(std::string name) {
    std::map<std::string, Manifests::ParameterItem>::iterator it = Get()->m_parameters.find(name);

    if (it == Get()->m_parameters.end()) {
        return std::string();
    }

    return std::string(it->second.m_value);
}

void Toundra::Streaming::ManifestInfo::SetParameter(std::string name, std::string value) {
    std::string parameterName = name;
    std::string parameterValue = value;

    Manifests::ParameterItem& parameter = Get()->m_parameters[name];
    parameter.m_name = parameterName;
    parameter.m_value = parameterValue;
}

void Toundra::Streaming::ManifestInfo::SetParameter(std::string name, int32_t value) {
    char text[16];
    Toundra::String::Format(text, sizeof(text), "%d", value);

    std::string parameterName = name;
    std::string parameterValue = std::string(text);

    Manifests::ParameterItem& parameter = Get()->m_parameters[name];
    parameter.m_name = parameterName;
    parameter.m_value = parameterValue;
}

void Toundra::Streaming::ManifestInfo::SetServerPathItem(std::string name, std::string path) {
    std::string serverPathName = name;
    std::string serverPathPath = path;

    Manifests::ServerPathItem& serverPath = Get()->m_serverPaths[name];
    serverPath.m_name = serverPathName;
    serverPath.m_path = serverPathPath;
}

void Toundra::Streaming::ManifestInfo::SetTransportItem(std::string name, const Manifests::TransportItem& item) {
    Get()->m_transports[name] = item;
}

void Toundra::Streaming::ManifestInfo::SetFileItem(std::string name, const Manifests::FileItem& item) {
    Get()->m_files[name] = item;

    if (Get()->m_transports.find(item.m_name) != Get()->m_transports.end()) {
        Get()->m_files[name].m_transportItem = item.m_name;
    }

    if (Get()->m_serverPaths.find(item.m_name) != Get()->m_serverPaths.end()) {
        Get()->m_files[name].m_path = item.m_name;
    }
}

void Toundra::Streaming::ManifestInfo::SetServerItem(std::string name, const Manifests::ServerItem& item) {
    Get()->m_servers[name] = item;
}

Toundra::Streaming::Manifests::FileItem* Toundra::Streaming::ManifestInfo::GetFileItem(const std::string& name) {
    std::map<std::string, Manifests::FileItem>::iterator it = Get()->m_files.find(name);

    if (it == Get()->m_files.end()) {
        return nullptr;
    }

    return &it->second;
}

Toundra::Streaming::Manifests::TransportItem* Toundra::Streaming::ManifestInfo::GetTransportItem(const std::string& name) {
    std::map<std::string, Manifests::FileItem>::iterator it = Get()->m_files.find(name);

    if (it == Get()->m_files.end()) {
        return nullptr;
    }

    return it->second.m_transport;
}

std::string Toundra::Streaming::ManifestInfo::GetRemotePath(const std::string& name) {
    Manifests::FileItem* file = GetFileItem(name);

    if (!file) {
        return std::string();
    }

    std::string location = Get()->GetRandomServerLocation(file->m_validServers);
    return location + file->GetRemotePath();
}

std::vector<std::string> Toundra::Streaming::ManifestInfo::GetFileList(const char* path) {
    std::vector<std::string> files;

    char directory[260];
    Toundra::File::MakeAbsolutePath(path, directory, sizeof(directory), false);

    char separator = Toundra::String::FirstPathSeparator(directory);
    int32_t length = strlen(directory);
    char last = length > 0 ? directory[length - 1] : '\0';

    if (!length || last != separator) {
        if (last == '/' || last == '\\') {
            length--;
        }

        if (length > 258) {
            length = 258;
        }

        directory[length] = separator;
        directory[length + 1] = '\0';
    }

    char normalized[260];
    char* dst = normalized;
    const char* src = directory;
    uint32_t left = 260;

    while (true) {
        char c = *src++;
        left--;

        if (!c) {
            break;
        }

        *dst++ = c == '/' ? '\\' : c;

        if (!left) {
            dst--;
            break;
        }
    }

    *dst = '\0';

    for (std::map<std::string, Manifests::FileItem>::iterator it = Get()->m_files.begin(); it != Get()->m_files.end(); ++it) {
        if (it->second.m_size <= 0) {
            continue;
        }

        const char* localPath = it->second.m_localPath.c_str();
        char localDirectory[260];
        char fileName[260];

        if (localPath) {
            const char* name = localPath;

            for (const char* cursor = localPath; *cursor; cursor++) {
                if (*cursor == '/' || *cursor == '\\') {
                    name = cursor + 1;
                }
            }

            int32_t directoryLength = name - localPath + 1;
            Toundra::String::Copy(localDirectory, localPath, directoryLength <= 260 ? directoryLength : 260);
            Toundra::String::Copy(fileName, name, 260);
        } else {
            localDirectory[0] = '\0';
            fileName[0] = '\0';
        }

        if (!_stricmp(normalized, localDirectory)) {
            files.push_back(std::string(fileName));
        }
    }

    return files;
}

void Toundra::Streaming::ManifestInfo::DeactivateServer(std::string url, const std::string& name) {
    if (!GetFileItem(name)) {
        return;
    }

    for (std::map<std::string, Manifests::ServerItem>::iterator it = Get()->m_servers.begin(); it != Get()->m_servers.end(); ++it) {
        uint32_t length = it->second.m_location.size();
        const char* location = it->second.m_location.c_str();

        if (location && !_strnicmp(url.c_str(), location, length) && it->second.m_canDeactivate >= 1) {
            it->second.m_active = false;
        }
    }
}

int32_t Toundra::Streaming::ManifestInfo::GetServerItemMaxRetry(std::string url, const std::string& name) {
    if (!GetFileItem(name)) {
        return 5;
    }

    for (std::map<std::string, Manifests::ServerItem>::iterator it = Get()->m_servers.begin(); it != Get()->m_servers.end(); ++it) {
        uint32_t length = it->second.m_location.size();
        const char* location = it->second.m_location.c_str();

        if (location && !_strnicmp(url.c_str(), location, length)) {
            return it->second.m_maxRetry;
        }
    }

    return 5;
}

int32_t Toundra::Streaming::FileManifest::GetBGPreloadSleep() {
    std::string value = ManifestInfo::GetParameter(std::string("bgpreloadsleep"));

    if (!value.size()) {
        return 100;
    }

    int32_t sleep = atol(value.c_str());

    if (sleep < 0) {
        sleep = 0;
    }

    return sleep;
}

bool Toundra::Streaming::FileManifest::GetIsStreamingTrial() {
    std::string value = ManifestInfo::GetParameter(std::string("istrial"));

    if (!value.size()) {
        return false;
    }

    return atol(value.c_str()) != 0;
}

bool Toundra::Streaming::FileManifest::SetSpeedTest(int32_t speedTest) {
    if (!speedTest) {
        return true;
    }

    int32_t minimum = 10;
    int32_t maximum = 1000;

    ManifestInfo::SetParameter(std::string("bgpreloadsleep"), 25000000 / speedTest);

    int32_t sleep = atol(ManifestInfo::GetParameter(std::string("bgpreloadsleep")).c_str());
    ManifestInfo::SetParameter(std::string("bgpreloadsleep"), sleep >= minimum ? sleep : minimum);

    sleep = atol(ManifestInfo::GetParameter(std::string("bgpreloadsleep")).c_str());
    ManifestInfo::SetParameter(std::string("bgpreloadsleep"), sleep <= maximum ? sleep : maximum);

    return true;
}

std::vector<std::string> Toundra::Streaming::FileManifest::GetFileList(const char* path) {
    return ManifestInfo::GetFileList(path);
}

void Toundra::Streaming::FileManifest::SetDefaultBgPreloadSleep(int32_t sleep) {
    ManifestInfo::SetParameter(std::string("bgpreloadsleep"), sleep);
}

bool Toundra::Streaming::Transport::ReadDirectFileFromBuffer(char* buffer, int32_t size) {
    char* line = buffer;

    if (!*line) {
        return true;
    }

    char* end = buffer + size;

    while (line < end) {
        char* value;
        char* tag;
        int32_t length;

        if (!SplitLine(line, &value, &tag, &length)) {
            Toundra::File::AddToLastErrorStack(0, "Transport::ReadDirectFile - GetItemTag failed", 20);
            return false;
        }

        line += length;

        if (tag && !_strnicmp(tag, "version", 7)) {
            if (atol(value) != 1) {
                return false;
            }
        } else {
            TRANSPORT_ITEM item;
            SplitItem(value, &item);

            Manifests::TransportItem transport;
            transport.m_name = item.m_name;
            transport.m_md5Size = item.m_md5Size;
            transport.m_splitSize = item.m_splitSize;

            ManifestInfo::SetTransportItem(std::string(item.m_name), transport);
        }

        if (!*line) {
            return true;
        }
    }

    return true;
}

bool Toundra::Streaming::SourceManifest::Initialize(const char* path) {
    if (!path || !*path) {
        return true;
    }

    if (s_httpPrefix && !_strnicmp(path, s_httpPrefix, strlen(s_httpPrefix))) {
        return ReadIndirectFile(path);
    }

    return ReadDirectFile(path);
}

bool Toundra::Streaming::ManifestInfo::ReadDirectFile(const char* path) {
    void* data;
    uint32_t size;

    if (!System_File::LoadFile(path, &data, &size, 4)) {
        Toundra::File::AddToLastErrorStack(0, "Manifests::ReadDirectFile - LoadFile failed", 20);
        return false;
    }

    bool result = this->ReadDirectFileFromBuffer(static_cast<char*>(data), size);
    Toundra::Memory::Free(data);

    if (!result) {
        Toundra::File::AddToLastErrorStack(0, "Manifests::ReadDirectFile - ReadDirectFileFromBuffer failed", 20);
    }

    return result;
}

bool Toundra::Streaming::FileManifest::ReadDirectFile(const char* path) {
    void* data;
    uint32_t size;

    if (!System_File::LoadFile(path, &data, &size, 4)) {
        Toundra::File::AddToLastErrorStack(0, "FileManifest::ReadDirectFile - LoadFile failed", 20);
        return false;
    }

    bool result = ReadDirectFileFromBuffer(static_cast<char*>(data), size);
    Toundra::Memory::Free(data);

    if (!result) {
        Toundra::File::AddToLastErrorStack(0, "FileManifest::ReadDirectFile - ReadDirectFileFromBuffer failed", 20);
    }

    return result;
}

bool Toundra::Streaming::SourceManifest::ReadDirectFileFromBuffer(char* buffer, int32_t size) {
    std::string base;
    std::string path;

    char* line = buffer;

    if (!*line) {
        return true;
    }

    char* end = buffer + size;

    while (line < end) {
        char* value;
        char* tag;
        int32_t length;

        if (!SplitLine(line, &value, &tag, &length)) {
            Toundra::Memory::Free(buffer);
            Toundra::File::AddToLastErrorStack(0, "SourceManifest::ReadDirectfile - GetItemTag failed", 20);
            return false;
        }

        char* next = &line[length];

        if (tag && !_strnicmp(tag, "version", 7)) {
            if (atol(value) != 1) {
                return false;
            }
        } else if (tag && !_strnicmp(tag, "source", 6)) {
            if (FileManifest::SplitServerItem(value, base, path)) {
                Manifests::ServerItem server;
                server.m_name = base;
                server.m_location = base;
                ManifestInfo::SetServerItem(std::string(base), server);
                ManifestInfo::SetServerPathItem(std::string("old-version1-base"), std::string(path));
            }
        } else {
            MANIFEST_ITEM item;
            SplitItem(value, &item);

            char sourcePath[260];

            if (item.m_path.size() != static_cast<size_t>(-1)) {
                const char* src = item.m_path.c_str();

                if (src) {
                    char* dst = sourcePath;
                    char* limit = &sourcePath[item.m_path.size()];

                    while (dst < limit) {
                        char c = *src++;

                        if (!c) {
                            break;
                        }

                        *dst++ = c;
                    }

                    *dst = '\0';
                } else {
                    sourcePath[0] = '\0';
                }
            }

            if (FileManifest::SplitServerItem(sourcePath, base, path)) {
                ManifestInfo::SetServerPathItem(std::string(item.m_name), std::string(path));
            }
        }

        if (!*next) {
            return true;
        }

        line = next;
    }

    return true;
}

bool Toundra::Streaming::Transport::ReadDirectFile(const char* path) {
    void* data;
    uint32_t size;

    if (!System_File::LoadFile(path, &data, &size, 4)) {
        Toundra::File::AddToLastErrorStack(0, "Transport::ReadDirectFile - failed to load file", 20);
        return false;
    }

    bool result = ReadDirectFileFromBuffer(static_cast<char*>(data), size);
    Toundra::Memory::Free(data);

    return result;
}

bool Toundra::Streaming::SourceManifest::ReadDirectFile(const char* path) {
    void* data;
    uint32_t size;

    if (!System_File::LoadFile(path, &data, &size, 4)) {
        Toundra::File::AddToLastErrorStack(0, "SourceManifest::ReadDirectfile - failed to load file", 20);
        return false;
    }

    bool result = ReadDirectFileFromBuffer(static_cast<char*>(data), size);
    Toundra::Memory::Free(data);

    return result;
}

bool Toundra::Streaming::FileManifest::ReadDirectFileFromBuffer(char* buffer, int32_t size) {
    char* line = buffer;

    if (!*line) {
        return true;
    }

    char* end = buffer + size;

    while (line < end) {
        char* value;
        char* tag;
        int32_t length;

        if (!SplitLine(line, &value, &tag, &length)) {
            Toundra::File::AddToLastErrorStack(0, "FileManifest::ReadDirectFileFromBuffer - GetItemTag failed", 20);
            return false;
        }

        char* next = &line[length];
        bool isItem = !tag;

        if (isItem) {
        } else if (!_strnicmp(tag, "version", 7)) {
            if (atol(value) != 1) {
                return false;
            }
        } else if (!_strnicmp(tag, "isTrial", 7)) {
            ManifestInfo::SetParameter(std::string("istrial"), std::string(value));
        } else if (!_strnicmp(tag, "manifest", 8)) {
            uint32_t prefixLength = s_httpPrefix ? strlen(s_httpPrefix) : 0;

            if (value && s_httpPrefix && !_strnicmp(value, s_httpPrefix, prefixLength)) {
                return ReadIndirectFile(value);
            }

            return ReadDirectFile(value);
        } else if (!_strnicmp(tag, "sourcemanifest", 14)) {
            if (!SourceManifest::Initialize(value)) {
                Toundra::File::AddToLastErrorStack(0, "FileManifest::ReadDirectFileFromBuffer - SourceManifest::Initialize failed", 20);
                return false;
            }
        } else if (!_strnicmp(tag, "transportmanifest", 17)) {
            if (value && *value) {
                bool result = _strnicmp(value, "http://", 7) ? Transport::ReadDirectFile(value) : Transport::ReadIndirectFile(value);

                if (!result) {
                    Toundra::File::AddToLastErrorStack(0, "FileManifest::ReadDirectFileFromBuffer - Transport::Initialize failed", 20);
                    return false;
                }
            }
        } else if (!_strnicmp(tag, "source", 6)) {
            std::string base;
            std::string path;

            if (SplitServerItem(value, base, path)) {
                Manifests::ServerItem server;
                server.m_name = base;
                server.m_location = base;
                ManifestInfo::SetServerItem(std::string(base), server);
                ManifestInfo::SetServerPathItem(std::string("old-version1-base"), std::string(path));
            }
        } else if (!_strnicmp(tag, "bgpreloadsleep", 14)) {
            ManifestInfo::SetParameter(std::string("bgpreloadsleep"), std::string(value));
        } else {
            isItem = true;
        }

        if (isItem) {
            MANIFEST_ITEM item;
            SplitItem(value, &item);

            if (!item.m_size) {
                if (Toundra::File::Exists(item.m_absolutePath.c_str()) != Toundra::File::EXISTENCE_DIRECTORY) {
                    Toundra::File::CreateDirectory(item.m_absolutePath.c_str(), true);
                }
            }

            std::string key = ResolveFilePath(item.m_path);

            Manifests::FileItem file;
            file.m_name = item.m_path;
            file.m_fileName = item.m_path;
            file.m_localPath = key;
            file.m_size = item.m_size;
            file.m_path.assign("old-version1-base", 17);
            file.m_fileVersion = item.m_fileVersion;
            file.m_transportItem = item.m_path;

            ManifestInfo::SetFileItem(std::string(key), file);
        }

        line = next;

        if (!*line) {
            return true;
        }
    }

    return true;
}

bool Toundra::Streaming::ManifestInfo::ReadDirectFileFromBuffer(char* buffer, int32_t size) {
    Manifests::ManifestItem* item = nullptr;
    char* line = buffer;

    if (!*line) {
        return true;
    }

    char* end = &buffer[size];

    while (line < end) {
        char* value;
        char* tag;
        int32_t length;

        if (!GetItemTag(line, &value, &tag, &length)) {
            Toundra::File::AddToLastErrorStack(0, "ManifestInfo::ReadDirectFileFromBuffer - GetItemTag failed", 20);
            return false;
        }

        char* next = &line[length];
        value = TrimLine(value);
        tag = TrimLine(tag);

        if (tag && !_stricmp(tag, "version")) {
            this->m_version = atol(value);

            if (this->m_version == 1) {
                return FileManifest::ReadDirectFileFromBuffer(next, size + next - buffer);
            }
        } else if (tag && !_stricmp(tag, "manifest")) {
            if (value && s_httpPrefix && !_strnicmp(value, s_httpPrefix, Toundra::String::Length(s_httpPrefix))) {
                this->ReadIndirectFile(value);
            } else {
                this->ReadDirectFile(value);
            }
        } else if (!item || !item->HandleTag(tag, value)) {
            item = this->HandleBaseTag(tag, value);

            if (!item) {
                Toundra::File::AddToLastErrorStack(0, "ManifestInfo::ReadDirectFileFromBuffer - Tag Parsing failed", 20);
                return false;
            }
        }

        if (!*next) {
            return true;
        }

        line = next;
    }

    return true;
}

bool Toundra::Streaming::ManifestInfo::Initialize(const char* path) {
    ManifestInfo* info = Get();

    if (!path) {
        return true;
    }

    bool result;

    if (s_httpPrefix && !_strnicmp(path, s_httpPrefix, strlen(s_httpPrefix))) {
        result = info->ReadIndirectFile(path);
    } else {
        result = info->ReadDirectFile(path);
    }

    if (!result) {
        return result;
    }

    return info->FinalizeManifestItems() & result;
}

int32_t System_Streaming::HttpCallback::GetTimeout() {
    return this->m_timeout;
}

void System_Streaming::HttpCallback::SetTimeOutValue(uint32_t timeout) {
    this->m_timeout = timeout;
}

bool System_Streaming::HttpCallback::ReceivedData(const void* data, int32_t size) {
    if (size > 0) {
        this->m_data.append(static_cast<const char*>(data), size);
        this->m_received += size;
    }

    return true;
}

bool System_Streaming::HttpCallback::ShouldBlock() {
    return true;
}
