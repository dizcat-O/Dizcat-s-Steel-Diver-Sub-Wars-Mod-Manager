/* Host test: sha256 against known vectors, the store index parser, package verification, version compare.
   test_store <store dir> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../app/source/core/fsutil.h"
#include "../../app/source/core/sha256.h"
#include "../../app/source/core/store.h"
#include "../../app/source/core/urlcheck.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } else printf("ok   line %d\n", __LINE__); } while (0)

int main(int argc, char **argv) {
    char hex[65];
    sha256_hex("", 0, hex);
    CHECK(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), "sha256 empty");
    sha256_hex("abc", 3, hex);
    CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "sha256 abc");
    char big[1000];
    memset(big, 'a', sizeof big);
    sha256_hex(big, sizeof big, hex);
    CHECK(!strcmp(hex, "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3"), "sha256 1000 x 'a'");

    CHECK(version_cmp("1.0.0", "1.0.0") == 0 && version_cmp("1.2.0", "1.10.0") < 0 && version_cmp("2.0.0", "1.99.99") > 0, "version compare");

    char path[600];
    snprintf(path, sizeof path, "%s/index.json", argv[1]);
    uint8_t *b; size_t n;
    CHECK(fsu_read_file(path, &b, &n) == 0, "read index");
    StoreList l;
    char err[100] = "";
    CHECK(store_parse((const char *)b, n, &l, err, sizeof err) == 0 && l.n == 2, "parse index: %d entries %s", l.n, err);
    for (int i = 0; i < l.n; i++) {
        snprintf(path, sizeof path, "%s/mods/%s.sdmod", argv[1], l.e[i].id);
        uint8_t *pk; size_t pn;
        CHECK(fsu_read_file(path, &pk, &pn) == 0, "package %s exists", l.e[i].id);
        CHECK(store_check_package(&l.e[i], pk, pn, err, sizeof err) == 0, "package %s verifies: %s", l.e[i].id, err);
        pk[pn / 2] ^= 1;
        CHECK(store_check_package(&l.e[i], pk, pn, err, sizeof err) != 0, "a flipped bit is rejected");
        free(pk);
    }
    store_free(&l);

    /* malformed entries are skipped, wrong schema rejected */
    const char *bad = "{\"schema\":1,\"mods\":[{\"id\":\"a\",\"name\":\"n\",\"version\":\"1.0.0\",\"url\":\"http://x\",\"sha256\":\"00\"},"
                      "{\"id\":\"ok\",\"name\":\"n\",\"version\":\"1.0.0\",\"url\":\"https://x/y.sdmod\",\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"}]}";
    CHECK(store_parse(bad, strlen(bad), &l, err, sizeof err) == 0 && l.n == 1 && !strcmp(l.e[0].id, "ok"), "malformed entries skipped (kept %d)", l.n);
    store_free(&l);
    CHECK(store_parse("{\"schema\":2,\"mods\":[]}", 22, &l, err, sizeof err) != 0, "wrong schema rejected");
    CHECK(store_parse("not json", 8, &l, err, sizeof err) != 0, "invalid json rejected");
    free(b);
    /* local stores: plain http only to a private network address, and only when asked for */
    CHECK(url_allowed("https://example.com/a", 0) && url_allowed("https://example.com/a", 1), "https always allowed");
    CHECK(!url_allowed("http://192.168.1.20:8000/index.json", 0), "lan http refused for the community store");
    CHECK(url_allowed("http://192.168.1.20:8000/index.json", 1) && url_allowed("http://10.0.0.5/x", 1) && url_allowed("http://172.16.4.2:80/x", 1) && url_allowed("http://172.31.255.1/x", 1), "private ranges accepted");
    CHECK(!url_allowed("http://8.8.8.8/x", 1) && !url_allowed("http://172.32.0.1/x", 1) && !url_allowed("http://192.169.1.1/x", 1) && !url_allowed("http://example.com/x", 1) && !url_allowed("http://192.168.1.20.evil.com/x", 1) && !url_allowed("ftp://192.168.1.20/x", 1), "public hosts and tricks refused");
    {
        const char *lan = "{\"schema\":1,\"mods\":[{\"id\":\"mine\",\"name\":\"Mine\",\"version\":\"1.0.0\",\"author\":\"me\",\"description\":\"d\",\"url\":\"http://192.168.1.20:8000/mods/mine.sdmod\",\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\",\"size\":10}]}";
        StoreList la = { 0 }, lb = { 0 };
        CHECK(store_parse(lan, strlen(lan), &la, err, sizeof err) == 0 && la.n == 0, "a LAN entry is skipped in the community index");
        CHECK(store_parse_ex(lan, strlen(lan), &lb, err, sizeof err, 1) == 0 && lb.n == 1, "a LAN entry is kept in a local store");
        StoreList base = { 0 };
        const char *comm = "{\"schema\":1,\"mods\":[{\"id\":\"pub\",\"name\":\"Pub\",\"version\":\"1.0.0\",\"author\":\"x\",\"description\":\"d\",\"url\":\"https://x/y.sdmod\",\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\",\"size\":10}]}";
        CHECK(store_parse(comm, strlen(comm), &base, err, sizeof err) == 0 && base.n == 1, "community index parses");
        int before = base.n;
        store_append(&base, &lb, 48);
        CHECK(base.n == before + 1, "local entry appended (%d -> %d)", before, base.n);
        store_free(&la); store_free(&base);
    }
    printf(fails ? "FAILED\n" : "ALL PASS\n");
    return fails ? 1 : 0;
}
