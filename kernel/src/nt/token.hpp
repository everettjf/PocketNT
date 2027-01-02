// Access tokens. There are a few accounts, no passwords and little enforcement: a token says
// who a program runs as, because programs and services ask.
#pragma once
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../object.hpp"

namespace pn {

enum class Account : u8 { User, System, LocalService, NetworkService, Anonymous };

struct SecurityAttribute {
    std::u16string name;
    u16 type = 0;  // 1=INT64, 2=UINT64, 3=STRING, 6=BOOLEAN, 0x10=OCTET_STRING
    u32 flags = 0;
    std::vector<u64> numbers;
    std::vector<std::u16string> texts;
    std::vector<std::vector<u8>> octets;
};

struct Token : Object {
    Token() : Object(ObjType::Token) {}
    Account account = Account::User;
    u32 session = 1;
    bool impersonation = false;
    u8 level = 2;  // SECURITY_IMPERSONATION_LEVEL
    u64 enabled = 0;  // privileges, by their LUID
    bool limited = false;  // Administrators only counts where it is denied something, and most privileges are gone
    bool bare = false;     // of the privileges only SeChangeNotify is left
    u8 trust = 0;          // integrity: 0 the account's own (high, or system), 1 medium, 2 low, 3 untrusted
    u32 logon = 0;    // whose groups it has: a record of its logon, 0 for the account's usual ones
    bool app_container = false;
    u8 package_origin = 3;  // PackageOrigin (2 = Inbox, 3 = Store)
    std::vector<u8> app_container_sid;                       // S-1-15-2-... when app_container is true
    std::vector<std::pair<std::vector<u8>, u32>> capabilities;  // capability SIDs + attributes (NtCreateLowBoxToken)
    std::vector<SecurityAttribute> security_attrs;
    u64 owner_pid = 0;  // remote process pid when opened via NtOpenProcessToken
    std::u16string package;         // full package name, empty for an unpackaged program
    std::u16string package_app_id;  // Application Id from AppxManifest.xml, defaults to "App"
    std::u16string package_family;  // package family name (Name_PublisherId)
    u64 id = 0;
};

std::u16string package_name(const std::u16string& path);
void set_token_package(Token& token, const std::u16string& path);
// The security attributes travel to a child process with the token, as bytes in the BootSpec.
std::string encode_security_attrs(const std::vector<SecurityAttribute>& attrs);
void decode_security_attrs(const std::string& data, std::vector<SecurityAttribute>& out);
std::shared_ptr<Token> make_token(u64 state);
// The parts that travel to another process, as one number.
u64 token_state(Object* token);
// Privilege numbers start at 2, leaving bit 8 (privilege 0) free.
// A zero state still describes the interactive user.
constexpr u64 kSessionZero = 1ull << 8;
constexpr u32 token_session(u64 state) { return state & kSessionZero ? 0 : 1; }
u64 system_token_state(u32 session = 0);
u64 user_token_state();  // what the user's programs start with
std::shared_ptr<Token> process_token();  // the one this process runs with
void set_process_token(u64 state);
std::shared_ptr<Token> effective_token();  // the thread's, else the process's

// What a security descriptor allows a token. generic: what the generic rights to read, write, execute and
// everything mean for the type of the object.
u32 generic_rights(u32 mask, const u32* generic);
// The rights that opening a file or pipe, or a registry key, with this mask gives.
u32 file_rights(u32 mask);
u32 key_rights(u32 mask);
u32 allowed_access(u64 sd, const Token& who, const u32* generic, u64 self = 0);

u32 write_sid(u64 at, u8 authority, std::initializer_list<u32> subs);
u32 write_account_sid(u64 at, Account a);
u32 integrity(const Token& t);  // 0x3000 is high

}  // namespace pn
