#include <test.h>
#include <nfs.c>
#include <nfs.h>
#include <item_lib.h>

static void test_MatchFSInFstab(void)
{
    AppendItem(&FSTABLIST, "fileserver1:/vol/vol10      /mnt/fileserver1/vol10     nfs     rw,intr,tcp,fg,rdirplus,noatime,_netdev", NULL);
    AppendItem(&FSTABLIST, "fileserver1:/vol/vol11      /mnt/fileserver1/vol11     nfs     rw,intr,tcp,fg,rdirplus,noatime,_netdev", NULL);
    AppendItem(&FSTABLIST, "#fileserver1:/vol/vol12     /mnt/fileserver1/vol12     nfs     rw,intr,tcp,fg,rdirplus,noatime,_netdev", NULL);
    AppendItem(&FSTABLIST, "UUID=4a147232-42f7-4e56-aa9e-744b09bce719 /               ext4    errors=remount-ro 0       1", NULL);
    AppendItem(&FSTABLIST, "UUID=b2cf5462-a10f-4d7d-b356-ecec5aea2103 none            swap    sw              0       0", NULL);
    AppendItem(&FSTABLIST, "none                     /proc/sys/fs/binfmt_misc             binfmt_misc defaults 0 0", NULL);
    AppendItem(&FSTABLIST, "fileserver2:/vol/vol10 	 /mnt/fileserver2/vol10 	 nfs 	 rw,intr,tcp,fg,noatime", NULL);
    AppendItem(&FSTABLIST, "fileserver2:/vol/vol11 	 /mnt/fileserver2/vol11 	 nfs 	 rw,intr,tcp,fg,noatime", NULL);
    AppendItem(&FSTABLIST, "#fileserver2:/vol/vol12 	 /mnt/fileserver2/vol12 	 nfs 	 rw,intr,tcp,fg,noatime", NULL);
    AppendItem(&FSTABLIST, "fileserver3:/vol/vol10 	 /mnt/fileserver3/vol10 	 nfs 	 rw,intr,tcp,fg #,noatime", NULL);
    AppendItem(&FSTABLIST, "fileserver3:/vol/vol11 	 /mnt/fileserver3/vol11 	 nfs 	 rw,intr,tcp,fg ,noatime # do we want noatime?", NULL);

    assert_true(MatchFSInFstab("/mnt/fileserver1/vol10"));
    assert_true(MatchFSInFstab("/mnt/fileserver1/vol11"));
    assert_false(MatchFSInFstab("/mnt/fileserver1/vol1"));

    assert_true(MatchFSInFstab("/mnt/fileserver2/vol10"));
    assert_true(MatchFSInFstab("/mnt/fileserver2/vol11"));
    assert_false(MatchFSInFstab("/mnt/fileserver2/vol1"));

    assert_false(MatchFSInFstab("/mnt/fileserver1/vol12"));
    assert_false(MatchFSInFstab("/mnt/fileserver2/vol12"));

    assert_true(MatchFSInFstab("/mnt/fileserver3/vol10"));
    assert_true(MatchFSInFstab("/mnt/fileserver3/vol11"));
    assert_false(MatchFSInFstab("/mnt/fileserver3/vol1"));
}

static void test_GetHostAndSource(void)
{
    char host[256], source[1024];

    GetHostAndSource("//server/share/dir", host, sizeof(host),
                     source, sizeof(source));
    assert_true(StringEqual(host, "//server"));
    assert_true(StringEqual(source, "/share/dir"));

    GetHostAndSource("panfs://server/volume", host, sizeof(host),
                     source, sizeof(source));
    assert_true(StringEqual(host, "panfs://server"));
    assert_true(StringEqual(source, "/volume"));

    GetHostAndSource("server:/export", host, sizeof(host),
                     source, sizeof(source));
    assert_true(StringEqual(host, "server"));
    assert_true(StringEqual(source, "/export"));

    /* The first field of a mount(8) line is whatever the filesystem was
     * mounted from (e.g. a FUSE fsname), so it may lack the separators... */
    GetHostAndSource("//server", host, sizeof(host), source, sizeof(source));
    assert_true(StringEqual(host, "//server"));
    assert_true(StringEqual(source, ""));

    GetHostAndSource("tmpfs", host, sizeof(host), source, sizeof(source));
    assert_true(StringEqual(host, "tmpfs"));
    assert_true(StringEqual(source, ""));

    /* ...or be longer than host and source. */
    char buf[CF_BUFSIZE];

    memset(buf, 'h', sizeof(buf));
    memcpy(buf, "//", 2);
    memcpy(buf + 2 + sizeof(host), "/share", sizeof("/share"));
    GetHostAndSource(buf, host, sizeof(host), source, sizeof(source));
    assert_true(StringEqual(host, ""));
    assert_true(StringEqual(source, ""));

    memset(buf, 'd', sizeof(buf));
    memcpy(buf, "//server/share/", 15);
    buf[sizeof(buf) - 1] = '\0';
    GetHostAndSource(buf, host, sizeof(host), source, sizeof(source));
    assert_true(StringEqual(host, ""));
    assert_true(StringEqual(source, ""));
}

int main()
{
    PRINT_TEST_BANNER();
    const UnitTest tests[] = {
        unit_test(test_MatchFSInFstab),
        unit_test(test_GetHostAndSource),
    };

    return run_tests(tests);
}


