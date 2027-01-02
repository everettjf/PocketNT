// Facts obtained from the internal child boot channel, not a guest-supplied
// startup flag. Finishing the wait and successfully logging on are distinct.
#pragma once
#include <cstdint>
#include <string>

namespace pn::win32k {
constexpr uint32_t kAccountsFailed = 3;

enum class InteractiveLogonOutcome { failed, succeeded };

constexpr bool accepts_logon_ready(bool complete, bool magic_matches,
                                   uint64_t thread, uint64_t expected_thread) {
    return complete && magic_matches && expected_thread && thread == expected_thread;
}

constexpr InteractiveLogonOutcome logon_outcome(bool ready_and_resumed, bool exit_complete,
                                                 bool exit_magic_matches, uint32_t exit_status) {
    return ready_and_resumed && exit_complete && exit_magic_matches && exit_status == 0
        ? InteractiveLogonOutcome::succeeded : InteractiveLogonOutcome::failed;
}

// The fixed LocalSystem logon helper has no need for the user's writable
// PATH/profile/temporary directory. This environment contains system paths
// only, not inherited HKCU variables, even before a user is authenticated.
inline std::u16string interactive_logon_environment() {
    constexpr char16_t environment[] =
        u"ComSpec=C:\\Windows\\System32\\cmd.exe\0"
        u"OS=Windows_NT\0"
        u"Path=C:\\Windows\\System32;C:\\Windows\0"
        u"SystemDrive=C:\0"
        u"SystemRoot=C:\\Windows\0"
        u"TEMP=C:\\Windows\\Temp\0"
        u"TMP=C:\\Windows\\Temp\0"
        u"USERDOMAIN=NT AUTHORITY\0"
        u"USERNAME=SYSTEM\0"
        u"USERPROFILE=C:\\Windows\\System32\\config\\systemprofile\0"
        u"windir=C:\\Windows\0";
    return std::u16string(environment, sizeof(environment)/sizeof(environment[0]));
}
}  // namespace pn::win32k
