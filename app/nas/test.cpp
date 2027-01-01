// Run in a fresh, private test directory. Exercise the socket and file paths
// using a deterministic fake share without network access.
#include "../../kernel/src/nas.hpp"
#include <sys/wait.h>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <cassert>

static int indexInDir;
static smb2dirent sample{};
static const char data[] = "Network read OK";
static smb2dir* fakeOpen(smb2_context*, const char* name) {
    indexInDir = 0;
    sample.name = *name ? "file.txt" : "folder";
    sample.st.smb2_type = *name ? SMB2_TYPE_FILE : SMB2_TYPE_DIRECTORY;
    sample.st.smb2_size = sizeof(data)-1;
    return reinterpret_cast<smb2dir*>(&sample);
}
#define smb2_connect_share(...) 0
#define smb2_init_context() reinterpret_cast<smb2_context*>(&sample)
#define smb2_set_timeout(...)
#define smb2_set_version(...)
#define smb2_set_seal(...)
#define smb2_set_user(...)
#define smb2_set_password(...)
#define smb2_get_nterror(...) 0
#define smb2_statvfs(ctx,name,out) ((out)->f_frsize=4096,(out)->f_blocks=4000000000ULL,(out)->f_bavail=1000000000ULL,0)
#define smb2_opendir fakeOpen
#define smb2_readdir(...) (indexInDir++ ? nullptr : &sample)
#define smb2_closedir(...)
#define smb2_open(...) reinterpret_cast<smb2fh*>(&sample)
#define smb2_get_max_read_size(...) 4
#define smb2_pread(ctx,fh,out,len,at) (memcpy(out,data+(at),len),int(len))
#define smb2_close(...)
#define main bridge_main
#include "bridge.cpp"
#undef main

int main(int argc, char** argv) {
    assert(argc == 2);
    setenv("POCKETNT_NAS", argv[1], 1);
    string r = argv[1], file = r + "/folder/file.txt";
    assert(!mkdir(r.c_str(),0700));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) _exit(bridge_main(argc,argv));
    for (int i=0; i<100 && !pn::nas_online(); i++) usleep(20000);
    assert(pn::nas_online());
    uint64_t sizes[2]{};
    assert(pn::nas_request(r,'S',sizes,sizeof sizes) == sizeof sizes);
    assert(sizes[0] == 16384000000000ULL && sizes[1] == 4096000000000ULL);
    assert(pn::nas_request(r+"/folder", 'L') == 0);
    assert(pn::nas_request(r+"/..", 'L') < 0);
    char buf[64]{};
    assert(pn::nas_request(file, 'R', buf, sizeof buf, 8) == 7);
    assert(string(buf) == "read OK");
    assert(pn::nas_request(file, 'F') == 0);
    int fd = open(file.c_str(), O_RDONLY);
    assert(read(fd,buf,sizeof buf) == sizeof(data)-1 && string(buf)==data);
    close(fd);
    kill(pid, SIGTERM);
    waitpid(pid,nullptr,0);
    unlink(file.c_str());
    rmdir((r+"/folder").c_str());
    rmdir(r.c_str());
    unlink((r+".sock").c_str());
    puts("PASS listing, path rejection, range reads, mmap backing");
}
