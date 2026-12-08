/*
  Copyright 2026 Northern.tech AS

  This file is part of CFEngine 3 - written and maintained by Northern.tech AS.

  This program is free software; you can redistribute it and/or modify it
  under the terms of the GNU General Public License as published by the
  Free Software Foundation; version 3.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program; if not, write to the Free Software
  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA

  To the extent this program is licensed as part of the Enterprise
  versions of CFEngine, the applicable Commercial Open Source License
  (COSL) may apply to this file if you as a licensee so wish it. See
  included file COSL.txt.
*/

#include <test.h>

#include <limits.h>
#ifndef NAME_MAX
#define NAME_MAX 255
#endif

#include <eval_context.h>       /* SetChangesChroot(), ToChangesChroot() */
#include <changes_chroot.h>     /* CHROOT_PKGS_OPS_FILE */
#include <file_lib.h>           /* DeleteDirectoryTree() */
#include <string_lib.h>         /* StringContains() */
#include <files_lib.h>          /* MakeParentDirectory() */
#include <json.h>               /* JsonParseFile() */
#include <string_sequence.h>    /* WriteLenPrefixedString() */
#include <writer.h>             /* FileWriter() */

#include <simulate_mode.h>

static char CHROOT_DIR[] = "/tmp/simulate_mode_test_chroot.XXXXXX";
static char ORIG_DIR[] = "/tmp/simulate_mode_test_orig.XXXXXX";
static char OUTPUT_FILE[PATH_MAX];

/* #csv contains "op,name,version,architecture" records terminated by "\r\n",
 * just like the records written by RecordPkgOperationInChroot(). */
static void write_pkgs_ops(const char *csv)
{
    FILE *file = fopen(ToChangesChroot(CHROOT_PKGS_OPS_FILE), "w");
    assert_true(file != NULL);
    assert_true(fputs(csv, file) >= 0);
    fclose(file);
}

/* Both DiffPkgOperations() and ManifestPkgOperations() print their reports
 * with puts(), so capture stdout into #output while calling #fn. */
static bool call_with_captured_stdout(bool (*fn)(void), char *output, size_t output_size)
{
    fflush(stdout);
    int saved_stdout = dup(STDOUT_FILENO);
    assert_true(saved_stdout != -1);

    char out_file[] = "/tmp/simulate_mode_test_out.XXXXXX";
    int out_fd = mkstemp(out_file);
    assert_true(out_fd != -1);
    assert_true(dup2(out_fd, STDOUT_FILENO) != -1);

    const bool ret = fn();

    fflush(stdout);
    assert_true(dup2(saved_stdout, STDOUT_FILENO) != -1);
    close(saved_stdout);

    assert_true(lseek(out_fd, 0, SEEK_SET) != -1);
    const ssize_t n_read = read(out_fd, output, output_size - 1);
    assert_true(n_read >= 0);
    output[n_read] = '\0';
    close(out_fd);
    unlink(out_file);

    return ret;
}

/* A recorded removal followed by a recorded installation of the same package
 * is a net installation, so the removal must not be reported. */
static void test_diff_install_cancels_removal(void)
{
    write_pkgs_ops("r,foo,,\r\n"
                   "i,foo,1.2.3,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [1.2.3]' would be installed"));
    assert_false(StringContains(output, "would be removed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* A package recorded with both a version and an architecture must be
 * reported with each in its own place. */
static void test_diff_version_and_architecture(void)
{
    assert_true(RecordPkgOperationInChroot(CHROOT_PKG_OPERATION_INSTALL,
                                           "foo", "1.2.3", "x86_64"));

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo-x86_64 [1.2.3]' would be installed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* A removal with a version and no install record to cancel is a removal to
 * report. */
static void test_diff_removal_with_version(void)
{
    write_pkgs_ops("r,foo,1.0,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [1.0]' would be removed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* A removal with a version that differs from the recorded installation would
 * fail, so only the installation is reported. */
static void test_diff_removal_with_other_version_keeps_install(void)
{
    write_pkgs_ops("i,foo,2.0,\r\n"
                   "r,foo,1.0,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [2.0]' would be installed"));
    assert_false(StringContains(output, "would be removed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

static void test_manifest_install_cancels_removal(void)
{
    write_pkgs_ops("r,foo,,\r\n"
                   "i,foo,1.2.3,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&ManifestPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [1.2.3]' would be present"));
    assert_false(StringContains(output, "would be absent"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* Two recorded installations of the same package without a version must be
 * reported once, not abort on comparing the empty versions. */
static void test_diff_repeated_unversioned_install(void)
{
    write_pkgs_ops("i,foo,,\r\n"
                   "i,foo,,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo' would be installed"));
    /* Reported once: the report has no other line. */
    assert_int_equal(StringCountTokens(output, strlen(output), "\n"), 1);

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* A versioned installation record is more specific than an unversioned one
 * of the same package, so it is the one to report. */
static void test_diff_unversioned_then_versioned_install(void)
{
    write_pkgs_ops("i,foo,,\r\n"
                   "i,foo,1.2.3,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [1.2.3]' would be installed"));
    assert_false(StringContains(output, "Package 'foo' would be installed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* An unversioned installation record must never replace an existing
 * versioned installation record of the same package. */
static void test_diff_versioned_then_unversioned_install(void)
{
    write_pkgs_ops("i,foo,1.2.3,\r\n"
                   "i,foo,,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [1.2.3]' would be installed"));
    assert_false(StringContains(output, "Package 'foo' would be installed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* When two installations are recorded with different versions and the first
 * has the higher version, the first record is kept. */
static void test_diff_install_higher_version_first_keeps_first(void)
{
    write_pkgs_ops("i,foo,2.0.0,\r\n"
                   "i,foo,1.0.0,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [2.0.0]' would be installed"));
    assert_false(StringContains(output, "Package 'foo [1.0.0]' would be installed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* When two installations are recorded with different versions and the last
 * has the higher version, the last record replaces the first. */
static void test_diff_install_higher_version_last_keeps_last(void)
{
    write_pkgs_ops("i,foo,1.0.0,\r\n"
                   "i,foo,2.0.0,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [2.0.0]' would be installed"));
    assert_false(StringContains(output, "Package 'foo [1.0.0]' would be installed"));

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

/* Two recorded installations of the same package with the same version
 * must be reported once. */
static void test_diff_repeated_versioned_install(void)
{
    write_pkgs_ops("i,foo,1.2.3,\r\n"
                   "i,foo,1.2.3,\r\n");

    char output[4096];
    assert_true(call_with_captured_stdout(&DiffPkgOperations, output, sizeof(output)));

    assert_true(StringContains(output, "Package 'foo [1.2.3]' would be installed"));
    /* Reported once: the report has no other line. */
    assert_int_equal(StringCountTokens(output, strlen(output), "\n"), 1);

    unlink(ToChangesChroot(CHROOT_PKGS_OPS_FILE));
}

static void write_records(const char *records_file,
                          const char *const records[], size_t n)
{
    unlink(ToChangesChroot(CHROOT_CHANGES_LIST_FILE));
    unlink(ToChangesChroot(CHROOT_RENAMES_LIST_FILE));
    FILE *file = fopen(ToChangesChroot(records_file), "w");
    assert_true(file != NULL);
    Writer *writer = FileWriter(file);
    for (size_t i = 0; i < n; i++)
    {
        assert_true(WriteLenPrefixedString(writer, records[i]));
    }
    WriterClose(writer);
}

static void create_file(const char *path, const char *content)
{
    FILE *file = fopen(path, "w");
    assert_true(file != NULL);
    assert_true(fputs(content, file) >= 0);
    fclose(file);
}

static JsonElement *write_and_parse_changes_to(const char *output_file)
{
    assert_true(WriteChangesJson(output_file));
    JsonElement *json = NULL;
    assert_int_equal(JsonParseFile(output_file, 1024 * 1024, &json),
                     JSON_PARSE_OK);
    return json;
}

static JsonElement *write_and_parse_changes(void)
{
    return write_and_parse_changes_to(OUTPUT_FILE);
}

static void test_json_created_file(void)
{
    /* Recorded twice, reported once. */
    char path[PATH_MAX];
    xsnprintf(path, sizeof(path), "%s/created \"file\"", ORIG_DIR);
    const char *const paths[] = {path, path};
    char chrooted[PATH_MAX];
    strlcpy(chrooted, ToChangesChroot(path), sizeof(chrooted));
    assert_true(MakeParentDirectory(chrooted, true, NULL));
    create_file(chrooted, "Hello, CFEngine!\n");
    write_records(CHROOT_CHANGES_LIST_FILE, paths, 2);

    JsonElement *json = write_and_parse_changes();
    assert_int_equal(
        JsonPrimitiveGetAsInteger(JsonObjectGet(json, "format_version")), 1);
    JsonElement *files = JsonObjectGetAsArray(json, "files");
    assert_int_equal(JsonLength(files), 1);
    JsonElement *file_info = JsonArrayGetAsObject(files, 0);
    assert_string_equal(JsonObjectGetAsString(file_info, "path"), path);
    assert_string_equal(JsonObjectGetAsString(file_info, "change"),
                        "created");
    assert_string_equal(JsonObjectGetAsString(file_info, "type"),
                        "regular file");
    JsonDestroy(json);
}

static void test_json_deleted_file(void)
{
    /* Exists outside of the chroot, but not in it. The second path exists
     * in neither, it was created and deleted by the run. */
    char path[PATH_MAX];
    xsnprintf(path, sizeof(path), "%s/deleted-file", ORIG_DIR);
    create_file(path, "");
    char transient[PATH_MAX];
    xsnprintf(transient, sizeof(transient), "%s/created-and-deleted",
              ORIG_DIR);
    const char *const paths[] = {path, transient};
    write_records(CHROOT_CHANGES_LIST_FILE, paths, 2);

    JsonElement *json = write_and_parse_changes();
    JsonElement *files = JsonObjectGetAsArray(json, "files");
    assert_int_equal(JsonLength(files), 1);
    JsonElement *file_info = JsonArrayGetAsObject(files, 0);
    assert_string_equal(JsonObjectGetAsString(file_info, "path"), path);
    assert_string_equal(JsonObjectGetAsString(file_info, "change"),
                        "deleted");
    assert_true(JsonObjectGet(file_info, "type") == NULL);
    JsonDestroy(json);
}

static void test_json_write_failure(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char bad_output[PATH_MAX];
    xsnprintf(bad_output, sizeof(bad_output), "%s/no-such-dir/out.json",
              ORIG_DIR);
    assert_false(WriteChangesJson(bad_output));
}

#ifndef __MINGW32__
static void test_json_output_shared_directory(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char dir[PATH_MAX], output[PATH_MAX];
    xsnprintf(dir, sizeof(dir), "%s/shared", ORIG_DIR);
    xsnprintf(output, sizeof(output), "%s/out.json", dir);
    assert_int_equal(mkdir(dir, 0700), 0);
    assert_int_equal(chmod(dir, 01777), 0);

    JsonDestroy(write_and_parse_changes_to(output));
    assert_int_equal(chmod(dir, 0700), 0);
}

static void test_json_output_symlink_parent(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char target[PATH_MAX], link_dir[PATH_MAX], output[PATH_MAX];
    xsnprintf(target, sizeof(target), "%s/sym-target", ORIG_DIR);
    xsnprintf(link_dir, sizeof(link_dir), "%s/sym-parent", ORIG_DIR);
    xsnprintf(output, sizeof(output), "%s/out.json", link_dir);
    assert_int_equal(mkdir(target, 0700), 0);
    assert_int_equal(symlink(target, link_dir), 0);

    JsonDestroy(write_and_parse_changes_to(output));
    char target_out[PATH_MAX];
    xsnprintf(target_out, sizeof(target_out), "%s/out.json", target);
    assert_true(PathExists(target_out));
}

#ifdef HAVE_LCHOWN
static void test_json_output_rejects_untrusted_symlink_parent(void)
{
    if (geteuid() != 0)
    {
        return;
    }

    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char target[PATH_MAX], link_dir[PATH_MAX], output[PATH_MAX];
    xsnprintf(target, sizeof(target), "%s/untrusted-target", ORIG_DIR);
    xsnprintf(link_dir, sizeof(link_dir), "%s/untrusted-link", ORIG_DIR);
    xsnprintf(output, sizeof(output), "%s/out.json", link_dir);
    assert_int_equal(mkdir(target, 0700), 0);
    assert_int_equal(symlink(target, link_dir), 0);
    assert_int_equal(lchown(link_dir, 12345, 12345), 0);

    assert_false(WriteChangesJson(output));
    char target_out[PATH_MAX];
    xsnprintf(target_out, sizeof(target_out), "%s/out.json", target);
    assert_false(PathExists(target_out));
}
#endif

static void test_json_output_rejects_dot_components(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char sub[PATH_MAX], path[PATH_MAX];
    xsnprintf(sub, sizeof(sub), "%s/dot-sub", ORIG_DIR);
    assert_int_equal(mkdir(sub, 0700), 0);

    xsnprintf(path, sizeof(path), "%s/./out.json", ORIG_DIR);
    assert_false(WriteChangesJson(path));
    assert_int_equal(errno, EINVAL);

    xsnprintf(path, sizeof(path), "%s/../out.json", sub);
    assert_false(WriteChangesJson(path));
    assert_int_equal(errno, EINVAL);

    xsnprintf(path, sizeof(path), "%s/.", sub);
    assert_false(WriteChangesJson(path));
    assert_int_equal(errno, EINVAL);

    xsnprintf(path, sizeof(path), "%s/..", sub);
    assert_false(WriteChangesJson(path));
    assert_int_equal(errno, EINVAL);

    xsnprintf(path, sizeof(path), "%s/", sub);
    assert_false(WriteChangesJson(path));
    assert_int_equal(errno, EINVAL);

    assert_false(WriteChangesJson("relative.json"));
    assert_int_equal(errno, EINVAL);
}

static void test_json_output_valid_utf8(void)
{
    char path[PATH_MAX];
    xsnprintf(path, sizeof(path),
              "%s/caf\xc3\xa9-\xe2\x82\xac-\xf0\x9f\x98\x80", ORIG_DIR);
    create_file(path, "");
    const char *const paths[] = {path};
    write_records(CHROOT_CHANGES_LIST_FILE, paths, 1);

    JsonElement *json = write_and_parse_changes();
    JsonElement *files = JsonObjectGetAsArray(json, "files");
    assert_int_equal(JsonLength(files), 1);
    JsonElement *file_info = JsonArrayGetAsObject(files, 0);
    assert_string_equal(JsonObjectGetAsString(file_info, "path"), path);
    JsonDestroy(json);

    Writer *document = FileRead(OUTPUT_FILE, 4096, NULL);
    assert_true(document != NULL);
    assert_true(StringContains(StringWriterData(document), "caf\xc3\xa9"));
    assert_false(StringContains(StringWriterData(document), "\\u00c3"));
    WriterClose(document);
}

#ifndef __APPLE__
static void test_json_output_rejects_invalid_utf8(void)
{
    const char *const bad_names[] = {
        "invalid-\xc3",
        "invalid-\x80",
        "invalid-\xc0\xaf",
        "invalid-\xed\xa0\x80",
        "invalid-\xf4\x90\x80\x80",
    };

    create_file(OUTPUT_FILE, "{}\n");
    struct stat before, after;
    assert_int_equal(lstat(OUTPUT_FILE, &before), 0);

    for (size_t i = 0; i < sizeof(bad_names) / sizeof(bad_names[0]); i++)
    {
        char path[PATH_MAX];
        xsnprintf(path, sizeof(path), "%s/%s", ORIG_DIR, bad_names[i]);
        create_file(path, "");
        const char *const paths[] = {path};
        write_records(CHROOT_CHANGES_LIST_FILE, paths, 1);

        assert_false(WriteChangesJson(OUTPUT_FILE));
        assert_int_equal(errno, EILSEQ);
        assert_int_equal(lstat(OUTPUT_FILE, &after), 0);
        assert_int_equal(before.st_ino, after.st_ino);
    }
}
#endif

static void test_json_output_preserves_literal_escape(void)
{
    char path[PATH_MAX];
    xsnprintf(path, sizeof(path), "%s/literal-\\u00e9", ORIG_DIR);
    create_file(path, "");
    const char *const paths[] = {path};
    write_records(CHROOT_CHANGES_LIST_FILE, paths, 1);

    assert_true(WriteChangesJson(OUTPUT_FILE));
    Writer *document = FileRead(OUTPUT_FILE, 4096, NULL);
    assert_true(document != NULL);
    assert_true(StringContains(StringWriterData(document),
                               "literal-\\\\u00e9"));
    WriterClose(document);
}

static void test_json_output_rejects_fifo(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char fifo[PATH_MAX];
    xsnprintf(fifo, sizeof(fifo), "%s/fifo", ORIG_DIR);
    assert_int_equal(mkfifo(fifo, 0600), 0);

    assert_false(WriteChangesJson(fifo));
    assert_int_equal(errno, EINVAL);
    struct stat st;
    assert_int_equal(lstat(fifo, &st), 0);
    assert_true(S_ISFIFO(st.st_mode));
}

static void test_json_output_rejects_fifo_parent(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char fifo[PATH_MAX], output[PATH_MAX];
    xsnprintf(fifo, sizeof(fifo), "%s/fifo-parent", ORIG_DIR);
    xsnprintf(output, sizeof(output), "%s/out.json", fifo);
    assert_int_equal(mkfifo(fifo, 0600), 0);

    alarm(5);
    assert_false(WriteChangesJson(output));
    const int error = errno;
    alarm(0);
    assert_int_equal(error, ENOTDIR);
}

static void test_json_output_rejects_directory_destination(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char dir[PATH_MAX];
    xsnprintf(dir, sizeof(dir), "%s/dir-dest", ORIG_DIR);
    assert_int_equal(mkdir(dir, 0700), 0);

    assert_false(WriteChangesJson(dir));
    assert_int_equal(errno, EISDIR);
    struct stat st;
    assert_int_equal(lstat(dir, &st), 0);
    assert_true(S_ISDIR(st.st_mode));
}

static void test_json_output_replaces_symlink_entry(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char target[PATH_MAX], link_path[PATH_MAX];
    xsnprintf(target, sizeof(target), "%s/sym-dest-target", ORIG_DIR);
    xsnprintf(link_path, sizeof(link_path), "%s/sym-dest-link", ORIG_DIR);
    create_file(target, "untouched\n");
    assert_int_equal(symlink(target, link_path), 0);

    JsonDestroy(write_and_parse_changes_to(link_path));

    struct stat st;
    assert_int_equal(lstat(link_path, &st), 0);
    assert_true(S_ISREG(st.st_mode));

    char buf[32] = {0};
    FILE *file = fopen(target, "r");
    assert_true(file != NULL);
    assert_true(fread(buf, 1, sizeof(buf) - 1, file) > 0);
    fclose(file);
    assert_string_equal(buf, "untouched\n");
}

static void test_json_output_link_not_written_through(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char other_file[PATH_MAX];
    xsnprintf(other_file, sizeof(other_file), "%s/other-file", ORIG_DIR);
    create_file(other_file, "keep\n");
    unlink(OUTPUT_FILE);
    assert_int_equal(link(other_file, OUTPUT_FILE), 0);

    JsonDestroy(write_and_parse_changes());

    char buf[16] = {0};
    FILE *file = fopen(other_file, "r");
    assert_true(file != NULL);
    assert_true(fread(buf, 1, sizeof(buf) - 1, file) > 0);
    fclose(file);
    assert_string_equal(buf, "keep\n");
}

static void test_json_output_long_basename(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char long_name[NAME_MAX + 1];
    memset(long_name, 'a', NAME_MAX);
    long_name[NAME_MAX] = '\0';
    char output[PATH_MAX];
    xsnprintf(output, sizeof(output), "%s/%s", ORIG_DIR, long_name);

    JsonDestroy(write_and_parse_changes_to(output));
    assert_int_equal(unlink(output), 0);
}

static void test_json_output_repeated_slashes(void)
{
    write_records(CHROOT_RENAMES_LIST_FILE, NULL, 0);
    char output[PATH_MAX];
    xsnprintf(output, sizeof(output), "%s///out.json", ORIG_DIR);

    JsonDestroy(write_and_parse_changes_to(output));
}
#endif  /* !__MINGW32__ */

int main()
{
    PRINT_TEST_BANNER();

    assert_true(mkdtemp(CHROOT_DIR) != NULL);
    assert_true(mkdtemp(ORIG_DIR) != NULL);
    xsnprintf(OUTPUT_FILE, sizeof(OUTPUT_FILE), "%s/out.json", ORIG_DIR);
    SetChangesChroot(CHROOT_DIR);

    const UnitTest tests[] =
    {
        unit_test(test_diff_install_cancels_removal),
        unit_test(test_diff_version_and_architecture),
        unit_test(test_diff_removal_with_version),
        unit_test(test_diff_removal_with_other_version_keeps_install),
        unit_test(test_manifest_install_cancels_removal),
        unit_test(test_diff_repeated_unversioned_install),
        unit_test(test_diff_unversioned_then_versioned_install),
        unit_test(test_diff_versioned_then_unversioned_install),
        unit_test(test_diff_install_higher_version_first_keeps_first),
        unit_test(test_diff_install_higher_version_last_keeps_last),
        unit_test(test_diff_repeated_versioned_install),
        unit_test(test_json_created_file),
        unit_test(test_json_deleted_file),
        unit_test(test_json_write_failure),
#ifndef __MINGW32__
        unit_test(test_json_output_shared_directory),
        unit_test(test_json_output_symlink_parent),
#ifdef HAVE_LCHOWN
        unit_test(test_json_output_rejects_untrusted_symlink_parent),
#endif
        unit_test(test_json_output_rejects_dot_components),
        unit_test(test_json_output_valid_utf8),
#ifndef __APPLE__
        unit_test(test_json_output_rejects_invalid_utf8),
#endif
        unit_test(test_json_output_preserves_literal_escape),
        unit_test(test_json_output_rejects_fifo),
        unit_test(test_json_output_rejects_fifo_parent),
        unit_test(test_json_output_rejects_directory_destination),
        unit_test(test_json_output_replaces_symlink_entry),
        unit_test(test_json_output_link_not_written_through),
        unit_test(test_json_output_long_basename),
        unit_test(test_json_output_repeated_slashes),
#endif
    };

    int ret = run_tests(tests);

    DeleteDirectoryTree(CHROOT_DIR);
    DeleteDirectoryTree(ORIG_DIR);
    rmdir(ORIG_DIR);
    rmdir(CHROOT_DIR);

    return ret;
}
