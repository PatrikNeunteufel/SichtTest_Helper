#include "Channel.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <aclapi.h>
#include <sddl.h>

#include <algorithm>
#include <cstdint>

#pragma comment(lib, "advapi32")

namespace sts
{
    namespace
    {
        constexpr uint32_t kMaxFrame = 16u * 1024u * 1024u;
        constexpr DWORD kWriteTimeoutMs = 2000;

        ChannelStatus fromCode(DWORD code, std::string& text)
        {
            if (code == ERROR_BROKEN_PIPE || code == ERROR_PIPE_NOT_CONNECTED || code == ERROR_NO_DATA)
            {
                text = "connection ended";
                return ChannelStatus::Disconnected;
            }
            text = "Windows-Fehler " + std::to_string(code);
            return ChannelStatus::Error;
        }
    }

    Channel::Channel()
        : m_readEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr))
        , m_writeEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
    }

    Channel::~Channel()
    {
        close();
        if (m_readEvent) CloseHandle(m_readEvent);
        if (m_writeEvent) CloseHandle(m_writeEvent);
    }

    ChannelStatus Channel::connect(const std::wstring& name, unsigned timeoutMs)
    {
        close();
        const std::wstring path = L"\\\\.\\pipe\\" + name;
        const ULONGLONG start = GetTickCount64();
        const ULONGLONG deadline = start + timeoutMs;
        // If a tester listens but no instance is free right now, a short wait is always worth it.
        const ULONGLONG busyDeadline = start + std::max(timeoutMs, 2000u);
        for (;;)
        {
            // SECURITY_IDENTIFICATION: the server must not act in our name.
            const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                         FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                                         nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                m_pipe = h;
                return ChannelStatus::Ok;
            }
            const DWORD code = GetLastError();
            if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PIPE_BUSY)
                return fromCode(code, m_writeError);
            if (code == ERROR_PIPE_BUSY)
            {
                if (GetTickCount64() >= busyDeadline)
                {
                    m_writeError = "the tester does not accept the connection";
                    return ChannelStatus::Error;
                }
                WaitNamedPipeW(path.c_str(), 100);
                continue;
            }
            if (GetTickCount64() >= deadline)
            {
                m_writeError = "no tester is listening";
                return ChannelStatus::Timeout;
            }
            Sleep(50);
        }
    }

    ChannelStatus Channel::send(const std::string& json)
    {
        if (json.size() > kMaxFrame)
        {
            m_writeError = "frame too large";
            return ChannelStatus::Error;
        }
        const auto n = static_cast<uint32_t>(json.size());
        std::string frame;
        frame.reserve(4 + json.size());
        for (int i = 0; i < 4; ++i) frame.push_back(static_cast<char>((n >> (8 * i)) & 0xffu));
        frame += json;
        return sendRaw(frame.data(), frame.size());
    }

    ChannelStatus Channel::sendRaw(const char* data, size_t count)
    {
        if (!m_pipe)
        {
            m_writeError = "not connected";
            return ChannelStatus::Disconnected;
        }
        while (count > 0)
        {
            OVERLAPPED ov{};
            ov.hEvent = m_writeEvent;
            const auto chunk = static_cast<DWORD>(std::min<size_t>(count, 1u << 20));
            if (!WriteFile(m_pipe, data, chunk, nullptr, &ov))
            {
                if (GetLastError() != ERROR_IO_PENDING) return fromCode(GetLastError(), m_writeError);
                // If the tester takes nothing, the application must not hang.
                if (WaitForSingleObject(m_writeEvent, kWriteTimeoutMs) != WAIT_OBJECT_0)
                    CancelIoEx(m_pipe, &ov);
            }
            DWORD written = 0;
            if (!GetOverlappedResult(m_pipe, &ov, &written, TRUE))
            {
                const DWORD code = GetLastError();
                if (code == ERROR_OPERATION_ABORTED)
                {
                    m_writeError = "the tester does not take anything";
                    return ChannelStatus::Timeout;
                }
                return fromCode(code, m_writeError);
            }
            data += written;
            count -= written;
        }
        return ChannelStatus::Ok;
    }

    ChannelStatus Channel::read(std::string& json, unsigned timeoutMs)
    {
        const ULONGLONG deadline = GetTickCount64() + timeoutMs;
        for (;;)
        {
            if (m_input.size() >= 4)
            {
                const auto* b = reinterpret_cast<const unsigned char*>(m_input.data());
                const uint32_t n = static_cast<uint32_t>(b[0]) | (static_cast<uint32_t>(b[1]) << 8)
                                 | (static_cast<uint32_t>(b[2]) << 16) | (static_cast<uint32_t>(b[3]) << 24);
                if (n > kMaxFrame)
                {
                    m_readError = "frame too large";
                    return ChannelStatus::Error;
                }
                if (m_input.size() >= 4u + n)
                {
                    json.assign(m_input, 4, n);
                    m_input.erase(0, 4u + n);
                    return ChannelStatus::Ok;
                }
            }
            if (!m_pipe)
            {
                m_readError = "not connected";
                return ChannelStatus::Disconnected;
            }

            char buffer[65536];
            OVERLAPPED ov{};
            ov.hEvent = m_readEvent;
            if (!ReadFile(m_pipe, buffer, sizeof buffer, nullptr, &ov))
            {
                const DWORD code = GetLastError();
                if (code != ERROR_IO_PENDING) return fromCode(code, m_readError);
                const ULONGLONG now = GetTickCount64();
                const DWORD wait = now >= deadline ? 0 : static_cast<DWORD>(deadline - now);
                if (WaitForSingleObject(m_readEvent, wait) != WAIT_OBJECT_0) CancelIoEx(m_pipe, &ov);
            }
            // Fetch even after cancelling: if something arrived at the same moment, it counts.
            DWORD received = 0;
            if (!GetOverlappedResult(m_pipe, &ov, &received, TRUE))
            {
                const DWORD code = GetLastError();
                if (code == ERROR_OPERATION_ABORTED)
                {
                    m_readError = "nothing within the time limit";
                    return ChannelStatus::Timeout;
                }
                return fromCode(code, m_readError);
            }
            m_input.append(buffer, received);
        }
    }

    void Channel::close()
    {
        if (m_pipe) CloseHandle(m_pipe);
        m_pipe = nullptr;
        m_input.clear();
    }

    std::string Channel::security() const
    {
        if (!m_pipe) return {};
        PSECURITY_DESCRIPTOR sd = nullptr;
        const SECURITY_INFORMATION what = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
        if (GetSecurityInfo(m_pipe, SE_KERNEL_OBJECT, what, nullptr, nullptr, nullptr, nullptr, &sd) != ERROR_SUCCESS)
            return {};
        std::string result;
        LPSTR text = nullptr;
        if (ConvertSecurityDescriptorToStringSecurityDescriptorA(sd, SDDL_REVISION_1, what, &text, nullptr))
        {
            result = text;
            LocalFree(text);
        }
        LocalFree(sd);
        return result;
    }
}
