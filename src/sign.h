/*
 * SHA-512 and the check of an Ed25519 signature, for updates (see sign.c).
 */
#ifndef MC_SIGN_H
#define MC_SIGN_H

typedef struct {
	unsigned long long h[8];
	unsigned long long total;    /* bytes so far */
	unsigned char buf[128];
	int n;
} Sha512;

void sha512_init(Sha512 *c);
void sha512_update(Sha512 *c, const unsigned char *data, unsigned long len);
void sha512_final(Sha512 *c, unsigned char out[64]);

/* 1 when sig (64 bytes) is the Ed25519 signature of msg by the public key pk (32 bytes) */
int ed25519_verify(const unsigned char sig[64], const unsigned char *msg, unsigned long len, const unsigned char pk[32]);

#endif
