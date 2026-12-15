#include "fs_policy.h"

#include <assert.h>
#include <stdio.h>

int main(void) {
    assert(ddvm_fs_policy_allows("/doc/readme.txt", DDVM_FS_ACCESS_READ));
    assert(ddvm_fs_policy_allows("/doc/new.txt", DDVM_FS_ACCESS_CREATE_FILE));
    assert(ddvm_fs_policy_allows("/doc/new.txt", DDVM_FS_ACCESS_MODIFY_FILE));
    assert(ddvm_fs_policy_allows("/resources/cache/item", DDVM_FS_ACCESS_DELETE));
    assert(ddvm_fs_policy_allows("/sourcecode/API/new", DDVM_FS_ACCESS_CREATE_DIRECTORY));
    assert(ddvm_fs_policy_allows("/debug/tool", DDVM_FS_ACCESS_EXECUTE));
    assert(ddvm_fs_policy_allows("/script/check.sh", DDVM_FS_ACCESS_EXECUTE));
    assert(ddvm_fs_policy_allows("/www/cgi/handler", DDVM_FS_ACCESS_EXECUTE));
    assert(!ddvm_fs_policy_allows("/www/web/app", DDVM_FS_ACCESS_EXECUTE));
    assert(!ddvm_fs_policy_allows("/www/mail/send", DDVM_FS_ACCESS_EXECUTE));
    assert(!ddvm_fs_policy_allows("/doc/tool", DDVM_FS_ACCESS_EXECUTE));
    assert(!ddvm_fs_policy_allows("/device/new", DDVM_FS_ACCESS_CREATE_FILE));
    assert(!ddvm_fs_policy_allows("/conf/new", DDVM_FS_ACCESS_CREATE_FILE));
    assert(!ddvm_fs_policy_allows("/doc", DDVM_FS_ACCESS_DELETE));
    assert(!ddvm_fs_policy_allows("/doc", DDVM_FS_ACCESS_RENAME));
    assert(!ddvm_fs_policy_allows("/", DDVM_FS_ACCESS_DELETE));
    assert(ddvm_fs_policy_is_protected("/sourcecode/API"));
    assert(!ddvm_fs_policy_is_protected("/doc/user-created"));
    assert(ddvm_fs_policy_can_rename("/doc/old", "/doc/new"));
    assert(!ddvm_fs_policy_can_rename("/doc", "/doc/new"));
    assert(!ddvm_fs_policy_allows("/doc/../device/file", DDVM_FS_ACCESS_READ));
    assert(!ddvm_fs_policy_allows("/doc//file", DDVM_FS_ACCESS_READ));
    assert(ddvm_fs_policy_allows("/tmp/session.txt", DDVM_FS_ACCESS_MODIFY_FILE));
    assert(ddvm_fs_policy_allows("/tmp/newdir", DDVM_FS_ACCESS_CREATE_DIRECTORY));
    assert(!ddvm_fs_policy_allows("/tmp/tool", DDVM_FS_ACCESS_EXECUTE));
    puts("DDVM guest filesystem access policy: PASS");
    return 0;
}
