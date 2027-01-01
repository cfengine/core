#include <test.h>

#include <cmockery.h>
#include <crypto.h>
#include <cf3.extern.h>
#include <client_protocol.h>
#include <string.h>

#include <openssl/bn.h>
#include <openssl/rand.h>

static int fail_bytes(unsigned char *buf, int num)
{
    (void) buf;
    (void) num;
    return 0;
}

static int ok_status(void)
{
    return 1;
}

static void noop_cleanup(void)
{
}

static int ok_seed(const void *buf, int num)
{
    (void) buf;
    (void) num;
    return 1;
}

static int ok_add(const void *buf, int num, double entropy)
{
    (void) buf;
    (void) num;
    (void) entropy;
    return 1;
}

static int fail_pseudorand(unsigned char *buf, int num)
{
    (void) buf;
    (void) num;
    return 0;
}

static void test_generate_random_bn_fails_closed(void **state)
{
    (void) state;
    RAND_METHOD failing =
    {
        ok_seed, fail_bytes, noop_cleanup, ok_add, fail_pseudorand, ok_status
    };
    assert_int_equal(RAND_set_rand_method(&failing), 1);

    BIGNUM *bn = BN_new();
    assert_true(bn != NULL);
    assert_false(GenerateRandomBN(bn, 256));
    assert_int_equal(BN_num_bits(bn), 0);

    BN_free(bn);
    assert_int_equal(RAND_set_rand_method(NULL), 1);
}

static void test_generate_random_bn_succeeds(void **state)
{
    (void) state;
    assert_int_equal(RAND_set_rand_method(NULL), 1);

    BIGNUM *bn = BN_new();
    assert_true(bn != NULL);
    assert_true(GenerateRandomBN(bn, 256));
    assert_int_equal(BN_num_bits(bn), 256);

    BN_free(bn);
}

static void test_authenticate_agent_rejects_failing_rng(void **state)
{
    (void) state;
    RAND_METHOD failing =
    {
        ok_seed, fail_bytes, noop_cleanup, ok_add, fail_pseudorand, ok_status
    };
    assert_int_equal(RAND_set_rand_method(&failing), 1);

    PRIVKEY = RSA_new();
    PUBKEY = RSA_new();
    assert_true(PRIVKEY != NULL);
    assert_true(PUBKEY != NULL);

    AgentConnection conn;
    memset(&conn, 0, sizeof(conn));

    bool result = AuthenticateAgent(&conn, true);

    assert_int_equal(RAND_set_rand_method(NULL), 1);
    RSA_free(PRIVKEY);
    RSA_free(PUBKEY);
    PRIVKEY = NULL;
    PUBKEY = NULL;

    assert_false(result);
}

int main()
{
    PRINT_TEST_BANNER();
    CryptoInitialize();

    const UnitTest tests[] =
    {
        unit_test(test_generate_random_bn_fails_closed),
        unit_test(test_generate_random_bn_succeeds),
        unit_test(test_authenticate_agent_rejects_failing_rng),
    };

    return run_tests(tests);
}
