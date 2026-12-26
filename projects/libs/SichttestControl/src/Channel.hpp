// Channel of the DLL to the tester (specification §4): a named pipe, directly through
// the Windows API — without Qt. The tester listens, the DLL connects.
//
// Frame: 4 bytes length (little endian) + one JSON object in UTF-8.
//
// The pipe is opened overlapped so that one thread can read while another writes:
// one thread may call read(), a second one send().

#pragma once

#include <string>

namespace sts
{
    enum class ChannelStatus
    {
        Ok,
        Timeout,      // nothing within the time limit (connect: no tester listens)
        Disconnected,   // the other side has ended the connection
        Error      // everything else, text in readError()/writeError()
    };

    class Channel
    {
    public:
        Channel();
        ~Channel();
        Channel(const Channel&) = delete;
        Channel& operator=(const Channel&) = delete;

        // name without the prefix: "sichttest-<user>" → \\.\pipe\sichttest-<user>
        // Timeout means here: no tester listens (timeoutMs 0 = one attempt).
        ChannelStatus connect(const std::wstring& name, unsigned timeoutMs);
        ChannelStatus send(const std::string& json);
        // Bytes as they are. If the tester takes nothing for 2 s: Timeout — the frame is
        // then incomplete and the connection has to be ended.
        ChannelStatus sendRaw(const char* data, size_t count);
        bool isOpen() const { return m_pipe != nullptr; }
        // One whole frame. If the time runs out, what was already read is kept.
        ChannelStatus read(std::string& json, unsigned timeoutMs);
        void close();

        // Owner and access list of the pipe as SDDL; empty if not readable.
        std::string security() const;

        const std::string& readError() const { return m_readError; }
        const std::string& writeError() const { return m_writeError; }

    private:
        void* m_pipe = nullptr;             // HANDLE
        void* m_readEvent = nullptr;     // HANDLE
        void* m_writeEvent = nullptr;  // HANDLE
        std::string m_input;
        std::string m_readError;
        std::string m_writeError;
    };
}
