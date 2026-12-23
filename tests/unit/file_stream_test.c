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

#include <platform.h>
#include <test.h>

#include <file_lib.h>
#include <file_stream.h>
#include <misc_lib.h>                                  /* xsnprintf */
#include <tls_generic.h>

static char TEST_DIR[] = "/tmp/file_stream_test.XXXXXX";
static char BASIS[PATH_MAX];
static char DEST[PATH_MAX];

/**
 * The TLS session is never connected, so the fetch fails when it sends the
 * signature. That is late enough for the basis file to have been opened.
 */
static void FetchWithoutConnection(void)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_method());
    assert_true(ctx != NULL);
    SSL *ssl = SSL_new(ctx);
    assert_true(ssl != NULL);

    assert_false(FileStreamFetch(ssl, BASIS, DEST, 0644, false));

    SSL_free(ssl);
    SSL_CTX_free(ctx);
}

static void test_failed_fetch_does_not_create_basis(void)
{
    struct stat sb;
    assert_int_equal(lstat(BASIS, &sb), -1);

    FetchWithoutConnection();

    assert_int_equal(lstat(BASIS, &sb), -1);
    assert_int_equal(errno, ENOENT);
    assert_int_equal(lstat(DEST, &sb), -1);
    assert_int_equal(errno, ENOENT);
}

static void test_failed_fetch_keeps_existing_basis(void)
{
    FILE *file = safe_fopen_create_perms(BASIS, "w", 0600);
    assert_true(file != NULL);
    assert_true(fputs("old", file) >= 0);
    assert_int_equal(fclose(file), 0);

    FetchWithoutConnection();

    struct stat sb;
    assert_int_equal(lstat(BASIS, &sb), 0);
    assert_int_equal(sb.st_size, strlen("old"));
    assert_int_equal(sb.st_mode & 0777, 0600);
    assert_int_equal(unlink(BASIS), 0);
}

int main()
{
    PRINT_TEST_BANNER();

    if (mkdtemp(TEST_DIR) == NULL)
    {
        perror("mkdtemp");
        return EXIT_FAILURE;
    }
    xsnprintf(BASIS, sizeof(BASIS), "%s/file", TEST_DIR);
    xsnprintf(DEST, sizeof(DEST), "%s/file.cfnew", TEST_DIR);

    const UnitTest tests[] = {
        unit_test(test_failed_fetch_does_not_create_basis),
        unit_test(test_failed_fetch_keeps_existing_basis),
    };
    const int ret = run_tests(tests);

    DeleteDirectoryTree(TEST_DIR);
    rmdir(TEST_DIR);
    return ret;
}
