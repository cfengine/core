#include <test.h>

#include <cfnet.h>
#include <connection_info.h>
#include <net.h>                                      /* SetSendTimeout() */
#include <tls_client.h>
#include <tls_generic.h>

#include <openssl/bn.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>

#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>

extern RSA *PRIVKEY, *PUBKEY;

#define TIME_LIMIT 2             /* seconds */
#define PEER_LIFETIME 15         /* seconds, the peer hangs up after this */
#define MAX_EXPECTED_TIME 8      /* seconds */

/* Keep sending a never-completed TLS record, one byte every 0.1 seconds. */
static void TrickleRecord(int sd, unsigned char content_type)
{
    const unsigned char header[] = { content_type, 0x03, 0x03, 0x40, 0x00 };
    if (send(sd, header, sizeof(header), 0) != sizeof(header))
    {
        return;
    }
    for (int i = 0; i < PEER_LIFETIME * 10; i++)
    {
        usleep(100 * 1000);
        if (send(sd, "x", 1, 0) != 1)
        {
            return;
        }
    }
}

static bool AcceptTLS(int sd)
{
    SSL_CTX *ctx = SSL_CTX_new(SSLv23_server_method());
    X509 *cert = TLSGenerateCertFromPrivKey(PRIVKEY);
    if (ctx == NULL || cert == NULL ||
        SSL_CTX_use_certificate(ctx, cert) != 1 ||
        SSL_CTX_use_RSAPrivateKey(ctx, PRIVKEY) != 1)
    {
        return false;
    }
    SSL_CTX_set_options(ctx, SSL_OP_NO_TICKET);

    SSL *ssl = SSL_new(ctx);
    return ssl != NULL && SSL_set_fd(ssl, sd) == 1 && SSL_accept(ssl) == 1;
}

/* Returns the PID of the peer process, #sd gets the socket connected to it. */
static pid_t StartPeer(bool handshake, int *sd)
{
    int sv[2];
    int ret = socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    assert_int_equal(ret, 0);

    pid_t pid = fork();
    assert_true(pid >= 0);
    if (pid == 0)
    {
        close(sv[0]);
        if (!handshake)
        {
            TrickleRecord(sv[1], 0x16 /* handshake */);
        }
        else if (AcceptTLS(sv[1]))
        {
            TrickleRecord(sv[1], 0x17 /* application data */);
        }
        _exit(0);
    }
    close(sv[1]);
    *sd = sv[0];
    return pid;
}

static ConnectionInfo *NewLimitedConnection(int sd)
{
    ConnectionInfo *info = ConnectionInfoNew();
    ConnectionInfoSetSocket(info, sd);
    ConnectionInfoSetProtocolVersion(info, CF_PROTOCOL_TLS);
    ConnectionInfoSetTimeLimit(info, TIME_LIMIT);
    return info;
}

static void Cleanup(ConnectionInfo *info, int sd, pid_t pid)
{
    ConnectionInfoDestroy(&info);
    close(sd);
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
}

static void test_deadline_during_handshake(void)
{
    int sd;
    pid_t pid = StartPeer(false, &sd);
    ConnectionInfo *info = NewLimitedConnection(sd);

    const time_t start = time(NULL);
    assert_int_equal(TLSTry(info), -1);
    assert_true(time(NULL) - start <= MAX_EXPECTED_TIME);
    assert_true(ConnectionInfoIsPastDeadline(info));
    assert_int_equal(info->status, CONNECTIONINFO_STATUS_BROKEN);

    Cleanup(info, sd, pid);
}

static void test_deadline_during_transfer(void)
{
    int sd;
    pid_t pid = StartPeer(true, &sd);
    ConnectionInfo *info = NewLimitedConnection(sd);

    const time_t start = time(NULL);
    assert_int_equal(TLSTry(info), 0);

    char buffer[CF_BUFSIZE];
    assert_int_equal(ReceiveTransaction(info, buffer, NULL), -1);
    assert_true(time(NULL) - start <= MAX_EXPECTED_TIME);
    assert_true(ConnectionInfoIsPastDeadline(info));
    assert_int_equal(info->status, CONNECTIONINFO_STATUS_BROKEN);

    Cleanup(info, sd, pid);
}

static void test_no_deadline_by_default(void)
{
    ConnectionInfo *info = ConnectionInfoNew();
    assert_false(ConnectionInfoIsPastDeadline(info));

    ConnectionInfoSetTimeLimit(info, 1);
    assert_false(ConnectionInfoIsPastDeadline(info));

    ConnectionInfoSetTimeLimit(info, 0);
    sleep(2);
    assert_false(ConnectionInfoIsPastDeadline(info));

    ConnectionInfoDestroy(&info);
}

static void test_send_timeout(void)
{
    int sv[2];
    int ret = socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    assert_int_equal(ret, 0);
    assert_int_equal(SetSendTimeout(sv[0], 1000), 0);

    /* Nobody reads from sv[1], so this blocks once the socket is full. */
    const char data[CF_BUFSIZE] = { 0 };
    ssize_t sent;
    do
    {
        sent = send(sv[0], data, sizeof(data), 0);
    } while (sent > 0);
    assert_true(sent == -1);
    assert_true(errno == EAGAIN || errno == EWOULDBLOCK);

    close(sv[0]);
    close(sv[1]);
}

static bool GenerateKeys(void)
{
    BIGNUM *exponent = BN_new();
    PRIVKEY = RSA_new();
    bool success = (exponent != NULL && PRIVKEY != NULL &&
                    BN_set_word(exponent, RSA_F4) == 1 &&
                    RSA_generate_key_ex(PRIVKEY, 2048, exponent, NULL) == 1);
    BN_free(exponent);
    PUBKEY = success ? RSAPublicKey_dup(PRIVKEY) : NULL;
    return PUBKEY != NULL;
}

int main(void)
{
    PRINT_TEST_BANNER();

    signal(SIGPIPE, SIG_IGN);
    if (!GenerateKeys() || !TLSClientInitialize(NULL, NULL))
    {
        fprintf(stderr, "Failed to set up TLS\n");
        return 1;
    }

    const UnitTest tests[] =
    {
        unit_test(test_no_deadline_by_default),
        unit_test(test_send_timeout),
        unit_test(test_deadline_during_handshake),
        unit_test(test_deadline_during_transfer),
    };
    int ret = run_tests(tests);

    TLSDeInitialize();
    return ret;
}
