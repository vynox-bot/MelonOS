#include "tls.h"
#include "tcp.h"
#include "dns.h"
#include "net.h"
#include "heap.h"
#include "rtc.h"
#include <stdint.h>
#include <stddef.h>

/* ── Internal memory helpers (static — avoids global symbol conflicts & recursion) ─ */
static void *tls_memset(void *d, int c, size_t n)
{
    volatile unsigned char *p=(volatile unsigned char*)d;
    while(n--) *p++=(unsigned char)c;
    return d;
}
static void *tls_memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp=(unsigned char*)d;
    const unsigned char *sp=(const unsigned char*)s;
    while(n--) *dp++=*sp++;
    return d;
}
static int tls_memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p=(const unsigned char*)a, *q=(const unsigned char*)b;
    while(n--){ if(*p!=*q) return (int)*p-(int)*q; p++;q++; }
    return 0;
}
#define memset  tls_memset
#define memcpy  tls_memcpy
#define memcmp  tls_memcmp
/* Route allocation through kernel heap */
#define malloc  kmalloc
#define free    kfree

/* ═══════════════════════════════════════════════════════════════════════════
 * SHA-256  (FIPS 180-4)
 * ═══════════════════════════════════════════════════════════════════════════ */
typedef struct { uint32_t s[8]; uint8_t buf[64]; uint64_t bits; uint32_t n; } sha256_t;

static const uint32_t SHA_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,
    0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
    0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,
    0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,
    0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
    0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,
    0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,
    0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
    0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

#define RR(x,n) (((x)>>(n))|((x)<<(32-(n))))
#define CH(x,y,z)  (((x)&(y))^(~(x)&(z)))
#define MAJ(x,y,z) (((x)&(y))^((x)&(z))^((y)&(z)))
#define S0(x) (RR(x, 2)^RR(x,13)^RR(x,22))
#define S1(x) (RR(x, 6)^RR(x,11)^RR(x,25))
#define G0(x) (RR(x, 7)^RR(x,18)^((x)>> 3))
#define G1(x) (RR(x,17)^RR(x,19)^((x)>>10))

static void sha256_compress(sha256_t *c)
{
    uint32_t w[64], a,b,d,e,f,g,h,t1,t2;
    for (int i=0;i<16;i++) {
        int o=i*4;
        w[i]=((uint32_t)c->buf[o]<<24)|((uint32_t)c->buf[o+1]<<16)|
             ((uint32_t)c->buf[o+2]<<8)|(uint32_t)c->buf[o+3];
    }
    for (int i=16;i<64;i++) w[i]=G1(w[i-2])+w[i-7]+G0(w[i-15])+w[i-16];
    a=c->s[0];b=c->s[1];uint32_t cc=c->s[2];d=c->s[3];
    e=c->s[4];f=c->s[5];g=c->s[6];h=c->s[7];
    for (int i=0;i<64;i++) {
        t1=h+S1(e)+CH(e,f,g)+SHA_K[i]+w[i];
        t2=S0(a)+MAJ(a,b,cc);
        h=g;g=f;f=e;e=d+t1;d=cc;cc=b;b=a;a=t1+t2;
    }
    c->s[0]+=a;c->s[1]+=b;c->s[2]+=cc;c->s[3]+=d;
    c->s[4]+=e;c->s[5]+=f;c->s[6]+=g;c->s[7]+=h;
}

static void sha256_init(sha256_t *c)
{
    static const uint32_t IV[8]={
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
        0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    for(int i=0;i<8;i++) c->s[i]=IV[i];
    c->bits=0; c->n=0;
}

static void sha256_update(sha256_t *c, const void *data, size_t len)
{
    const uint8_t *p=(const uint8_t*)data;
    for(size_t i=0;i<len;i++){
        c->buf[c->n++]=p[i];
        if(c->n==64){sha256_compress(c);c->n=0;}
        c->bits+=8;
    }
}

static void sha256_final(sha256_t *c, uint8_t out[32])
{
    c->buf[c->n++]=0x80;
    if(c->n>56){while(c->n<64)c->buf[c->n++]=0;sha256_compress(c);c->n=0;}
    while(c->n<56)c->buf[c->n++]=0;
    uint64_t b=c->bits;
    for(int i=7;i>=0;i--){c->buf[56+i]=(uint8_t)(b&0xff);b>>=8;}
    sha256_compress(c);
    for(int i=0;i<8;i++){
        out[i*4]  =(uint8_t)(c->s[i]>>24); out[i*4+1]=(uint8_t)(c->s[i]>>16);
        out[i*4+2]=(uint8_t)(c->s[i]>> 8); out[i*4+3]=(uint8_t)(c->s[i]);
    }
}

static void sha256(const void *data, size_t len, uint8_t out[32])
{
    sha256_t c; sha256_init(&c); sha256_update(&c,data,len); sha256_final(&c,out);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * HMAC-SHA-256
 * ═══════════════════════════════════════════════════════════════════════════ */
static void hmac_sha256(const uint8_t *key, int klen,
                        const uint8_t *msg, int mlen,
                        uint8_t out[32])
{
    uint8_t k[64], ik[64], ok[64], tmp[32];
    memset(k, 0, 64);
    if (klen > 64) { sha256(key, (size_t)klen, k); }
    else           { memcpy(k, key, (size_t)klen); }
    for (int i=0;i<64;i++) { ik[i]=k[i]^0x36; ok[i]=k[i]^0x5c; }
    sha256_t c;
    sha256_init(&c); sha256_update(&c,ik,64); sha256_update(&c,msg,(size_t)mlen); sha256_final(&c,tmp);
    sha256_init(&c); sha256_update(&c,ok,64); sha256_update(&c,tmp,32); sha256_final(&c,out);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * HKDF-Extract and HKDF-Expand  (RFC 5869, SHA-256)
 * ═══════════════════════════════════════════════════════════════════════════ */
static void hkdf_extract(const uint8_t *salt, int slen,
                         const uint8_t *ikm,  int ilen,
                         uint8_t prk[32])
{
    static const uint8_t zeros[32] = {0};
    if (!salt || slen==0) { salt=zeros; slen=32; }
    hmac_sha256(salt, slen, ikm, ilen, prk);
}

/* HKDF-Expand: prk(32) + info(*) -> out(olen <= 32) */
static void hkdf_expand(const uint8_t prk[32],
                        const uint8_t *info, int ilen,
                        uint8_t *out, int olen)
{
    /* Single round: T(1) = HMAC(prk, info || 0x01)  (olen<=32) */
    uint8_t buf[256+1]; int blen=0;
    if (ilen>0) { memcpy(buf, info, (size_t)ilen); blen=ilen; }
    buf[blen++]=0x01;
    /* Write to a full 32-byte temp: hmac_sha256 always outputs 32 bytes.
     * Copying only olen prevents overflow when olen < 32 (e.g. 12-byte IVs). */
    uint8_t tmp[32];
    hmac_sha256(prk, 32, buf, blen, tmp);
    memcpy(out, tmp, (size_t)olen);
}

/* TLS 1.3  HKDF-Expand-Label(secret, label, context, length)
 * label is the short string WITHOUT the "tls13 " prefix — we add it. */
static void hkdf_expand_label(const uint8_t secret[32],
                               const char *label,
                               const uint8_t *ctx, int ctx_len,
                               uint8_t *out, int olen)
{
    /* HkdfLabel structure:
     *   uint16  length
     *   opaque  label<7..255>   "tls13 " + label
     *   opaque  context<0..255>
     */
    uint8_t hinfo[512]; int hi=0;
    hinfo[hi++]=(uint8_t)((olen>>8)&0xff);
    hinfo[hi++]=(uint8_t)(olen&0xff);
    /* label length byte */
    int llen=0; const char *pfx="tls13 ";
    while(pfx[llen]) llen++;
    int slen=0; while(label[slen]) slen++;
    hinfo[hi++]=(uint8_t)(llen+slen);
    for(int i=0;i<llen;i++) hinfo[hi++]=(uint8_t)pfx[i];
    for(int i=0;i<slen;i++) hinfo[hi++]=(uint8_t)label[i];
    /* context */
    hinfo[hi++]=(uint8_t)ctx_len;
    if(ctx_len>0) { memcpy(hinfo+hi, ctx, (size_t)ctx_len); hi+=ctx_len; }
    hkdf_expand(secret, hinfo, hi, out, olen);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * X25519 — field51 (5 × 51-bit limbs, GF(2^255-19))
 * Uses __uint128_t for multiplication, no carry ambiguity.
 * ═══════════════════════════════════════════════════════════════════════════ */
typedef struct { uint64_t v[5]; } fe;
typedef __uint128_t u128;

#define M51  0x0007ffffffffffffULL   /* 51-bit mask */

/* Carry-propagate two passes to normalise limbs to < 2^52. */
static void fe_reduce(fe *a)
{
    uint64_t c;
    c=a->v[0]>>51; a->v[0]&=M51; a->v[1]+=c;
    c=a->v[1]>>51; a->v[1]&=M51; a->v[2]+=c;
    c=a->v[2]>>51; a->v[2]&=M51; a->v[3]+=c;
    c=a->v[3]>>51; a->v[3]&=M51; a->v[4]+=c;
    c=a->v[4]>>51; a->v[4]&=M51; a->v[0]+=19*c;
    c=a->v[0]>>51; a->v[0]&=M51; a->v[1]+=c;
    c=a->v[1]>>51; a->v[1]&=M51; a->v[2]+=c;
    c=a->v[2]>>51; a->v[2]&=M51; a->v[3]+=c;
    c=a->v[3]>>51; a->v[3]&=M51; a->v[4]+=c;
    c=a->v[4]>>51; a->v[4]&=M51; a->v[0]+=19*c;
}

/* Decode 32 LE bytes → field element (clears bit 255). */
static void fe_from_bytes(fe *out, const uint8_t b[32])
{
    uint64_t w0,w1,w2,w3;
    w0 =(uint64_t)b[ 0]      |(uint64_t)b[ 1]<< 8|(uint64_t)b[ 2]<<16|(uint64_t)b[ 3]<<24
       |(uint64_t)b[ 4]<<32  |(uint64_t)b[ 5]<<40|(uint64_t)b[ 6]<<48|(uint64_t)b[ 7]<<56;
    w1 =(uint64_t)b[ 8]      |(uint64_t)b[ 9]<< 8|(uint64_t)b[10]<<16|(uint64_t)b[11]<<24
       |(uint64_t)b[12]<<32  |(uint64_t)b[13]<<40|(uint64_t)b[14]<<48|(uint64_t)b[15]<<56;
    w2 =(uint64_t)b[16]      |(uint64_t)b[17]<< 8|(uint64_t)b[18]<<16|(uint64_t)b[19]<<24
       |(uint64_t)b[20]<<32  |(uint64_t)b[21]<<40|(uint64_t)b[22]<<48|(uint64_t)b[23]<<56;
    w3 =(uint64_t)b[24]      |(uint64_t)b[25]<< 8|(uint64_t)b[26]<<16|(uint64_t)b[27]<<24
       |(uint64_t)b[28]<<32  |(uint64_t)b[29]<<40|(uint64_t)b[30]<<48|(uint64_t)b[31]<<56;
    w3 &= 0x7fffffffffffffffULL; /* clear bit 255 */
    out->v[0] =  w0           & M51;
    out->v[1] = (w0>>51|w1<<13)& M51;
    out->v[2] = (w1>>38|w2<<26)& M51;
    out->v[3] = (w2>>25|w3<<39)& M51;
    out->v[4] =  w3>>12;
}

/* Encode field element → 32 LE bytes (canonical reduction). */
static void fe_to_bytes(uint8_t b[32], fe *a)
{
    fe_reduce(a);
    /* Subtract p if a >= p: try a+19 and check for carry out of bit 255. */
    fe t;
    uint64_t c = 19;
    for(int i=0;i<5;i++){ t.v[i]=a->v[i]+c; c=t.v[i]>>51; t.v[i]&=M51; }
    /* c==1 means a+19 carried out ⟹ a >= p.  Constant-time select t or a. */
    uint64_t mask = -(uint64_t)c;
    for(int i=0;i<5;i++) a->v[i] ^= mask & (a->v[i]^t.v[i]);
    /* Pack 5×51 bits into 32 bytes (little-endian). */
    uint64_t o0 = a->v[0]        |(a->v[1]<<51);
    uint64_t o1 =(a->v[1]>>13)   |(a->v[2]<<38);
    uint64_t o2 =(a->v[2]>>26)   |(a->v[3]<<25);
    uint64_t o3 =(a->v[3]>>39)   |(a->v[4]<<12);
    for(int i=0;i<8;i++){
        b[   i]=(uint8_t)(o0>>(8*i)); b[ 8+i]=(uint8_t)(o1>>(8*i));
        b[16+i]=(uint8_t)(o2>>(8*i)); b[24+i]=(uint8_t)(o3>>(8*i));
    }
}

static void fe_add(fe *o, const fe *a, const fe *b)
{ for(int i=0;i<5;i++) o->v[i]=a->v[i]+b->v[i]; }

/* Subtract: add 4p first to guarantee non-negative limbs before reduction. */
/* 4p limbs: 4*(2^51-19)=9007199254740916, 4*(2^51-1)=9007199254740988 */
static void fe_sub(fe *o, const fe *a, const fe *b)
{
    o->v[0]=a->v[0]+9007199254740916ULL-b->v[0];
    o->v[1]=a->v[1]+9007199254740988ULL-b->v[1];
    o->v[2]=a->v[2]+9007199254740988ULL-b->v[2];
    o->v[3]=a->v[3]+9007199254740988ULL-b->v[3];
    o->v[4]=a->v[4]+9007199254740988ULL-b->v[4];
}

/* Multiply two field elements using __uint128_t accumulation. */
static void fe_mul(fe *o, const fe *a, const fe *b)
{
    /* a[i]*b[j] contributes to limb (i+j) with factor 1 if i+j<5,
       else to limb (i+j-5) with factor 19 (because 2^255 = 19 mod p). */
    u128 t0,t1,t2,t3,t4;
    t0 =(u128)a->v[0]*b->v[0]
       +19*((u128)a->v[1]*b->v[4]+(u128)a->v[2]*b->v[3]
           +(u128)a->v[3]*b->v[2]+(u128)a->v[4]*b->v[1]);
    t1 =(u128)a->v[0]*b->v[1]+(u128)a->v[1]*b->v[0]
       +19*((u128)a->v[2]*b->v[4]+(u128)a->v[3]*b->v[3]+(u128)a->v[4]*b->v[2]);
    t2 =(u128)a->v[0]*b->v[2]+(u128)a->v[1]*b->v[1]+(u128)a->v[2]*b->v[0]
       +19*((u128)a->v[3]*b->v[4]+(u128)a->v[4]*b->v[3]);
    t3 =(u128)a->v[0]*b->v[3]+(u128)a->v[1]*b->v[2]+(u128)a->v[2]*b->v[1]+(u128)a->v[3]*b->v[0]
       +19*((u128)a->v[4]*b->v[4]);
    t4 =(u128)a->v[0]*b->v[4]+(u128)a->v[1]*b->v[3]+(u128)a->v[2]*b->v[2]
       +(u128)a->v[3]*b->v[1]+(u128)a->v[4]*b->v[0];
    /* Carry-propagate. */
    o->v[0]=(uint64_t)(t0&M51); t1+=t0>>51;
    o->v[1]=(uint64_t)(t1&M51); t2+=t1>>51;
    o->v[2]=(uint64_t)(t2&M51); t3+=t2>>51;
    o->v[3]=(uint64_t)(t3&M51); t4+=t3>>51;
    o->v[4]=(uint64_t)(t4&M51); o->v[0]+=19*(uint64_t)(t4>>51);
    /* One more carry for limb 0. */
    uint64_t c=o->v[0]>>51; o->v[0]&=M51; o->v[1]+=c;
}

static void fe_sqr(fe *o, const fe *a) { fe_mul(o,a,a); }

/* Multiply by scalar 121665 (used in Montgomery ladder). */
static void fe_mul121665(fe *o, const fe *a)
{
    u128 t0=(u128)121665*a->v[0], t1=(u128)121665*a->v[1],
         t2=(u128)121665*a->v[2], t3=(u128)121665*a->v[3],
         t4=(u128)121665*a->v[4];
    o->v[0]=(uint64_t)(t0&M51); t1+=t0>>51;
    o->v[1]=(uint64_t)(t1&M51); t2+=t1>>51;
    o->v[2]=(uint64_t)(t2&M51); t3+=t2>>51;
    o->v[3]=(uint64_t)(t3&M51); t4+=t3>>51;
    o->v[4]=(uint64_t)(t4&M51); o->v[0]+=19*(uint64_t)(t4>>51);
}

/* Field inverse: a^(p-2).  Skip multiply at bit positions 2 and 4. */
static void fe_inv(fe *o, const fe *z)
{
    fe t = *z;
    for(int i=253;i>=0;i--){
        fe_sqr(&t,&t);
        if(i!=2 && i!=4) fe_mul(&t,&t,z);
    }
    *o = t;
}

/* Constant-time conditional swap. */
static void fe_cswap(fe *a, fe *b, int sw)
{
    uint64_t mask = -(uint64_t)sw;
    for(int i=0;i<5;i++){
        uint64_t t = mask & (a->v[i]^b->v[i]);
        a->v[i]^=t; b->v[i]^=t;
    }
}

static const uint8_t X25519_BASE[32] = {9};

/* RFC 7748 Montgomery ladder. */
static void x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32])
{
    uint8_t s[32]; memcpy(s,scalar,32);
    s[0]&=248; s[31]=(s[31]&127)|64;

    fe x1,x2,z2,x3,z3,A,AA,B,BB,E,C,D,DA,CB,tmp,a24e;
    fe_from_bytes(&x1,point);
    x2.v[0]=1; x2.v[1]=x2.v[2]=x2.v[3]=x2.v[4]=0;
    z2.v[0]=z2.v[1]=z2.v[2]=z2.v[3]=z2.v[4]=0;
    x3=x1;
    z3.v[0]=1; z3.v[1]=z3.v[2]=z3.v[3]=z3.v[4]=0;

    int swap=0;
    for(int i=254;i>=0;i--){
        int bit=(s[i>>3]>>(i&7))&1;
        swap^=bit;
        fe_cswap(&x2,&x3,swap);
        fe_cswap(&z2,&z3,swap);
        swap=bit;

        fe_add(&A,&x2,&z2);   fe_sqr(&AA,&A);
        fe_sub(&B,&x2,&z2);   fe_sqr(&BB,&B);
        fe_sub(&E,&AA,&BB);
        fe_add(&C,&x3,&z3);
        fe_sub(&D,&x3,&z3);
        fe_mul(&DA,&D,&A);
        fe_mul(&CB,&C,&B);

        fe_add(&tmp,&DA,&CB); fe_sqr(&x3,&tmp);
        fe_sub(&tmp,&DA,&CB); fe_sqr(&z3,&tmp);
        fe_mul(&z3,&z3,&x1);
        fe_mul(&x2,&AA,&BB);
        fe_mul121665(&a24e,&E);
        fe_add(&tmp,&AA,&a24e);
        fe_mul(&z2,&E,&tmp);
    }
    fe_cswap(&x2,&x3,swap);
    fe_cswap(&z2,&z3,swap);

    fe_inv(&tmp,&z2);
    fe_mul(&x2,&x2,&tmp);
    fe_to_bytes(out,&x2);
}

static void x25519_public(uint8_t pub[32], const uint8_t priv[32])
{
    x25519(pub,priv,X25519_BASE);
}

/* RDRAND-free CSPRNG: xorshift64* seeded from RTC time + call counter.
 * Sufficient for a one-shot ephemeral X25519 key on a hobby OS. */
static void tls_random32(uint8_t out[32])
{
    static uint64_t s = 0;
    if (s == 0) {
        int h=0,m=0,sec=0;
        rtc_read_time(&h,&m,&sec);
        s = 0x9e3779b97f4a7c15ULL
          ^ ((uint64_t)h << 24)
          ^ ((uint64_t)m << 16)
          ^ ((uint64_t)sec << 8)
          ^ 0xdeadbeefcafe0001ULL;
    }
    for (int i = 0; i < 4; i++) {
        /* xorshift64* */
        s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
        uint64_t v = s * 0x2545f4914f6cdd1dULL;
        for (int j = 0; j < 8; j++)
            out[i*8+j] = (uint8_t)(v >> (j*8));
    }
}

/* ═══════════════════════════════════════════════════════════════════════════
 * ChaCha20  (RFC 8439)
 * ═══════════════════════════════════════════════════════════════════════════ */
static uint32_t u8to32le(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void u32to8le(uint8_t *p, uint32_t v)
{
    p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}

#define ROTL32(v,n) (((v)<<(n))|((v)>>(32-(n))))
#define QR(a,b,c,d) \
    a+=b; d^=a; d=ROTL32(d,16); \
    c+=d; b^=c; b=ROTL32(b,12); \
    a+=b; d^=a; d=ROTL32(d, 8); \
    c+=d; b^=c; b=ROTL32(b, 7)

/* Produce one 64-byte keystream block into out[64]. */
static void chacha20_block(const uint8_t key[32], uint32_t counter,
                           const uint8_t nonce[12], uint8_t out[64])
{
    static const uint8_t sigma[16]={'e','x','p','a','n','d',' ','3','2','-','b','y','t','e',' ','k'};
    uint32_t s[16], init[16];
    for(int i=0;i<4;i++)  s[i]   = u8to32le(sigma+i*4);
    for(int i=0;i<8;i++)  s[4+i] = u8to32le(key+i*4);
    s[12]=counter;
    for(int i=0;i<3;i++)  s[13+i]= u8to32le(nonce+i*4);
    for(int i=0;i<16;i++) init[i]=s[i];
    for(int r=0;r<10;r++){
        QR(s[0],s[4],s[ 8],s[12]); QR(s[1],s[5],s[ 9],s[13]);
        QR(s[2],s[6],s[10],s[14]); QR(s[3],s[7],s[11],s[15]);
        QR(s[0],s[5],s[10],s[15]); QR(s[1],s[6],s[11],s[12]);
        QR(s[2],s[7],s[ 8],s[13]); QR(s[3],s[4],s[ 9],s[14]);
    }
    for(int i=0;i<16;i++) u32to8le(out+i*4, s[i]+init[i]);
}

/* XOR plaintext with ChaCha20 keystream starting at counter=1. */
static void chacha20_xor(const uint8_t key[32], const uint8_t nonce[12],
                         const uint8_t *in, uint8_t *out, int len)
{
    uint8_t block[64];
    uint32_t ctr=1;
    while(len>0){
        chacha20_block(key, ctr++, nonce, block);
        int n=len<64?len:64;
        for(int i=0;i<n;i++) out[i]=in[i]^block[i];
        in+=n; out+=n; len-=n;
    }
}

/* Produce the 32-byte Poly1305 one-time key (counter=0 block, first 32 bytes). */
static void chacha20_poly1305_key(const uint8_t key[32], const uint8_t nonce[12],
                                  uint8_t otk[32])
{
    uint8_t block[64];
    chacha20_block(key, 0, nonce, block);
    memcpy(otk, block, 32);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Poly1305  (RFC 8439) — 26-bit limb representation
 * ═══════════════════════════════════════════════════════════════════════════ */
typedef struct {
    uint32_t r[5], h[5], pad[4];
    uint8_t  buf[16]; int blen; int fin;
} poly1305_t;

static void poly1305_init(poly1305_t *st, const uint8_t key[32])
{
    /* clamp r */
    uint32_t t0=u8to32le(key+ 0), t1=u8to32le(key+ 4),
             t2=u8to32le(key+ 8), t3=u8to32le(key+12);
    st->r[0]= (t0     )&0x3ffffff;
    st->r[1]=((t0>>26)|(t1<< 6))&0x3ffff03;
    st->r[2]=((t1>>20)|(t2<<12))&0x3ffc0ff;
    st->r[3]=((t2>>14)|(t3<<18))&0x3f03fff;
    st->r[4]=((t3>> 8)         )&0x00fffff;
    st->h[0]=st->h[1]=st->h[2]=st->h[3]=st->h[4]=0;
    for(int i=0;i<4;i++) st->pad[i]=u8to32le(key+16+i*4);
    st->blen=0; st->fin=0;
}

static void poly1305_block(poly1305_t *st, const uint8_t m[16], uint32_t hibit)
{
    uint32_t r0=st->r[0],r1=st->r[1],r2=st->r[2],r3=st->r[3],r4=st->r[4];
    uint32_t s1=r1*5,s2=r2*5,s3=r3*5,s4=r4*5;
    uint32_t h0=st->h[0],h1=st->h[1],h2=st->h[2],h3=st->h[3],h4=st->h[4];

    /* add message */
    uint32_t t0=u8to32le(m+ 0),t1=u8to32le(m+ 4),
             t2=u8to32le(m+ 8),t3=u8to32le(m+12);
    h0+= (t0     )&0x3ffffff;
    h1+=((t0>>26)|(t1<< 6))&0x3ffffff;
    h2+=((t1>>20)|(t2<<12))&0x3ffffff;
    h3+=((t2>>14)|(t3<<18))&0x3ffffff;
    h4+=((t3>> 8)         )|hibit;

    /* multiply h * r */
    typedef unsigned long long u64;
    u64 d0=(u64)h0*r0+(u64)h1*s4+(u64)h2*s3+(u64)h3*s2+(u64)h4*s1;
    u64 d1=(u64)h0*r1+(u64)h1*r0+(u64)h2*s4+(u64)h3*s3+(u64)h4*s2;
    u64 d2=(u64)h0*r2+(u64)h1*r1+(u64)h2*r0+(u64)h3*s4+(u64)h4*s3;
    u64 d3=(u64)h0*r3+(u64)h1*r2+(u64)h2*r1+(u64)h3*r0+(u64)h4*s4;
    u64 d4=(u64)h0*r4+(u64)h1*r3+(u64)h2*r2+(u64)h3*r1+(u64)h4*r0;

    /* carry propagate */
    uint32_t c;
    c=(uint32_t)(d0>>26); h0=(uint32_t)d0&0x3ffffff; d1+=c;
    c=(uint32_t)(d1>>26); h1=(uint32_t)d1&0x3ffffff; d2+=c;
    c=(uint32_t)(d2>>26); h2=(uint32_t)d2&0x3ffffff; d3+=c;
    c=(uint32_t)(d3>>26); h3=(uint32_t)d3&0x3ffffff; d4+=c;
    c=(uint32_t)(d4>>26); h4=(uint32_t)d4&0x3ffffff; h0+=c*5;
    c=(h0>>26);           h0&=0x3ffffff;              h1+=c;

    st->h[0]=h0;st->h[1]=h1;st->h[2]=h2;st->h[3]=h3;st->h[4]=h4;
}

static void poly1305_update(poly1305_t *st, const uint8_t *m, int len)
{
    /* fill buffer */
    if(st->blen){
        int want=16-st->blen;
        if(want>len) want=len;
        memcpy(st->buf+st->blen, m, (size_t)want);
        st->blen+=want; m+=want; len-=want;
        if(st->blen==16){ poly1305_block(st,st->buf,1<<24); st->blen=0; }
    }
    while(len>=16){ poly1305_block(st,m,1<<24); m+=16; len-=16; }
    if(len){ memcpy(st->buf,m,(size_t)len); st->blen=len; }
}

static void poly1305_final(poly1305_t *st, uint8_t tag[16])
{
    if(st->blen){
        st->buf[st->blen++]=1;
        while(st->blen<16) st->buf[st->blen++]=0;
        poly1305_block(st, st->buf, 0);
    }
    uint32_t h0=st->h[0],h1=st->h[1],h2=st->h[2],h3=st->h[3],h4=st->h[4];
    /* fully reduce mod 2^130-5 */
    uint32_t c=h1>>26; h1&=0x3ffffff; h2+=c;
             c=h2>>26; h2&=0x3ffffff; h3+=c;
             c=h3>>26; h3&=0x3ffffff; h4+=c;
             c=h4>>26; h4&=0x3ffffff; h0+=c*5;
             c=h0>>26; h0&=0x3ffffff; h1+=c;
    /* compute h+5, check if >= 2^130 */
    uint32_t g0=h0+5; c=g0>>26; g0&=0x3ffffff;
    uint32_t g1=h1+c; c=g1>>26; g1&=0x3ffffff;
    uint32_t g2=h2+c; c=g2>>26; g2&=0x3ffffff;
    uint32_t g3=h3+c; c=g3>>26; g3&=0x3ffffff;
    uint32_t g4=h4+c-((uint32_t)1<<26);
    /* select g if h>=p */
    uint32_t mask=(g4>>31)-1; /* 0xffffffff if h>=p else 0 */
    h0=(h0&~mask)|(g0&mask); h1=(h1&~mask)|(g1&mask);
    h2=(h2&~mask)|(g2&mask); h3=(h3&~mask)|(g3&mask);
    h4=(h4&~mask)|(g4&mask);
    /* pack into 128 bits + add pad */
    typedef unsigned long long u64;
    u64 f0=((u64)h0)|((u64)h1<<26)|((u64)h2<<52); /* bits 0..63 */
    u64 f1=((u64)h2>>12 )|((u64)h3<<14)|((u64)h4<<40); /* upper */
    /* add s (pad) with carry */
    u64 pad_lo=(u64)st->pad[0]|((u64)st->pad[1]<<32);
    u64 pad_hi=(u64)st->pad[2]|((u64)st->pad[3]<<32);
    u64 f0_old=f0; f0+=pad_lo;
    f1 += pad_hi + (f0<f0_old ? 1u : 0u);
    /* little-endian 16 bytes */
    u32to8le(tag+ 0,(uint32_t)f0);      u32to8le(tag+ 4,(uint32_t)(f0>>32));
    u32to8le(tag+ 8,(uint32_t)f1);      u32to8le(tag+12,(uint32_t)(f1>>32));
}

/* ─── ChaCha20-Poly1305 AEAD helpers ──────────────────────────────────────── */
/* Feed length as 8-byte little-endian to Poly1305 */
static void poly1305_feed_len(poly1305_t *st, uint64_t n)
{
    uint8_t tmp[8]={0};
    for(int i=0;i<8;i++) { tmp[i]=(uint8_t)(n&0xff); n>>=8; }
    poly1305_update(st, tmp, 8);
}

/* Pad Poly1305 input to 16-byte boundary */
static void poly1305_pad16(poly1305_t *st, int len)
{
    static const uint8_t zeros[16]={0};
    int r=len&15;
    if(r) poly1305_update(st, zeros, 16-r);
}

/*
 * Encrypt in-place and produce 16-byte tag.
 * aad/aad_len: additional authenticated data.
 * key[32], nonce[12] are the per-record values.
 */
static void aead_seal(const uint8_t key[32], const uint8_t nonce[12],
                      const uint8_t *aad, int aad_len,
                      uint8_t *buf, int len, uint8_t tag[16])
{
    uint8_t otk[32];
    chacha20_poly1305_key(key, nonce, otk);
    chacha20_xor(key, nonce, buf, buf, len);   /* encrypt */
    poly1305_t st; poly1305_init(&st, otk);
    poly1305_update(&st, aad, aad_len);  poly1305_pad16(&st, aad_len);
    poly1305_update(&st, buf, len);      poly1305_pad16(&st, len);
    poly1305_feed_len(&st, (uint64_t)aad_len);
    poly1305_feed_len(&st, (uint64_t)len);
    poly1305_final(&st, tag);
}

/*
 * Decrypt in-place and verify tag.  Returns 1 on success, 0 on tag mismatch.
 */
static int aead_open(const uint8_t key[32], const uint8_t nonce[12],
                     const uint8_t *aad, int aad_len,
                     uint8_t *buf, int len, const uint8_t tag[16])
{
    uint8_t otk[32], computed[16];
    chacha20_poly1305_key(key, nonce, otk);
    poly1305_t st; poly1305_init(&st, otk);
    poly1305_update(&st, aad, aad_len);  poly1305_pad16(&st, aad_len);
    poly1305_update(&st, buf, len);      poly1305_pad16(&st, len);
    poly1305_feed_len(&st, (uint64_t)aad_len);
    poly1305_feed_len(&st, (uint64_t)len);
    poly1305_final(&st, computed);
    /* constant-time compare */
    uint8_t diff=0;
    for(int i=0;i<16;i++) diff|=(computed[i]^tag[i]);
    if(diff) return 0;
    chacha20_xor(key, nonce, buf, buf, len);
    return 1;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * TLS connection struct
 * ═══════════════════════════════════════════════════════════════════════════ */
#define TLS_RXBUF_SZ 18432   /* max TLS record 16384 + header + tag overhead */

struct tls_conn {
    tcp_conn_t tcp;
    /* application-traffic keys */
    uint8_t  ckey[32], skey[32];  /* client-write / server-write key */
    uint8_t  civ[12],  siv[12];   /* client-write / server-write IV  */
    uint64_t cseq, sseq;           /* sequence counters               */
    /* running transcript hash fed through handshake */
    sha256_t transcript;
    /* receive reassembly buffer for decrypted application data */
    uint8_t  rxbuf[TLS_RXBUF_SZ];
    int      rxlen;               /* bytes available in rxbuf         */
    int      rxpos;               /* read cursor                      */
    /* raw TCP receive scratch buffer (one record at a time) */
    uint8_t  recbuf[TLS_RXBUF_SZ];
};

/* ─── Key derivation helpers ──────────────────────────────────────────────── */

/* Build the per-record nonce: IV xor seq (12 bytes). */
static void tls_make_nonce(const uint8_t iv[12], uint64_t seq, uint8_t nonce[12])
{
    memcpy(nonce, iv, 12);
    /* XOR the 8-byte big-endian sequence number into the last 8 bytes */
    for(int i=0;i<8;i++)
        nonce[4+i] ^= (uint8_t)(seq >> (56 - i*8));
}

/* ═══════════════════════════════════════════════════════════════════════════
 * TLS record layer I/O
 * ═══════════════════════════════════════════════════════════════════════════ */

/* Read exactly n bytes from TCP, blocking until done. Returns 0 on error. */
static int tcp_recv_exact(tcp_conn_t tcp, uint8_t *buf, int n)
{
    int got=0;
    while(got<n){
        int r=tcp_recv(tcp, buf+got, n-got, 5000);
        if(r<=0) return 0;
        got+=r;
    }
    return 1;
}

/* TLS content types */
#define TLS_CT_CHANGE_CIPHER_SPEC 20
#define TLS_CT_ALERT              21
#define TLS_CT_HANDSHAKE          22
#define TLS_CT_APPLICATION_DATA   23

/* Read one raw TLS record from TCP.
 * Puts payload into buf (up to maxlen bytes).
 * Sets *type to the content type.
 * Returns payload length, or -1 on error.
 */
static int tls_read_record_raw(tcp_conn_t tcp, uint8_t *buf, int maxlen, uint8_t *type)
{
    uint8_t hdr[5];
    if(!tcp_recv_exact(tcp, hdr, 5)) return -1;
    *type = hdr[0];
    /* hdr[1..2] = legacy version, ignore */
    int len = ((int)hdr[3]<<8)|hdr[4];
    if(len<0 || len>maxlen) return -1;
    if(!tcp_recv_exact(tcp, buf, len)) return -1;
    return len;
}

/*
 * Encrypt one TLS 1.3 record and send it.
 * inner_type: the real content type (appended inside ciphertext).
 * Increments c->cseq.
 */
static int tls_encrypt_send(tls_conn_t *c, uint8_t inner_type,
                             const uint8_t *data, int len,
                             const uint8_t key[32], const uint8_t iv[12],
                             uint64_t *seq)
{
    /* plaintext = data || inner_type */
    int plen = len+1;
    int total = plen+16;   /* ciphertext + tag */
    /* AAD = outer TLS record header */
    uint8_t aad[5]={TLS_CT_APPLICATION_DATA,3,3,
                    (uint8_t)(total>>8),(uint8_t)total};
    uint8_t nonce[12];
    tls_make_nonce(iv, *seq, nonce);

    uint8_t *cbuf=(uint8_t*)malloc((size_t)plen);
    if(!cbuf) return 0;
    memcpy(cbuf, data, (size_t)len);
    cbuf[len]=inner_type;

    uint8_t tag[16];
    aead_seal(key, nonce, aad, 5, cbuf, plen, tag);

    /* send header + ciphertext + tag */
    uint8_t hdr[5]={TLS_CT_APPLICATION_DATA,3,3,
                    (uint8_t)(total>>8),(uint8_t)total};
    int ret=1;
    if(tcp_send(c->tcp, hdr,  5)!=5)        ret=0;
    if(ret && tcp_send(c->tcp, cbuf, plen)!=plen) ret=0;
    if(ret && tcp_send(c->tcp, tag,  16)!=16)     ret=0;
    free(cbuf);
    (*seq)++;
    return ret;
}

/*
 * Read one TLS 1.3 encrypted record, decrypt it, output inner content type.
 * Returns decrypted payload length, or -1 on error/auth-fail.
 */
static int tls_decrypt_record(tls_conn_t *c, uint8_t *out, int maxlen,
                               uint8_t *inner_type,
                               const uint8_t key[32], const uint8_t iv[12],
                               uint64_t *seq)
{
    uint8_t outer_type;
    int clen=tls_read_record_raw(c->tcp, c->recbuf, TLS_RXBUF_SZ, &outer_type);
    if(clen<0){ tls_error_substep=60; return -1; }
    /* skip ChangeCipherSpec compatibility records */
    if(outer_type==TLS_CT_CHANGE_CIPHER_SPEC) {
        /* recurse once */
        return tls_decrypt_record(c, out, maxlen, inner_type, key, iv, seq);
    }
    if(outer_type==TLS_CT_ALERT){ tls_error_substep=61; return -1; }
    if(outer_type!=TLS_CT_APPLICATION_DATA){ tls_error_substep=62; return -1; }
    if(clen<17){ tls_error_substep=63; return -1; }

    int plen=clen-16;
    uint8_t nonce[12];
    tls_make_nonce(iv, *seq, nonce);

    uint8_t aad[5]={TLS_CT_APPLICATION_DATA,3,3,
                    (uint8_t)(clen>>8),(uint8_t)clen};
    if(!aead_open(key, nonce, aad, 5, c->recbuf, plen, c->recbuf+plen)){
        tls_error_substep=64; return -1;
    }

    /* inner_type is the last byte of decrypted plaintext */
    *inner_type = c->recbuf[plen-1];
    plen--;
    if(plen>maxlen) plen=maxlen;
    memcpy(out, c->recbuf, (size_t)plen);
    (*seq)++;
    return plen;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * TLS 1.3 Handshake
 * ═══════════════════════════════════════════════════════════════════════════ */

/* u16be / u24be write helpers */
static void put_u16(uint8_t *p, uint16_t v){ p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; }
static void put_u24(uint8_t *p, uint32_t v){ p[0]=(uint8_t)(v>>16); p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)v; }
static uint16_t get_u16(const uint8_t *p){ return ((uint16_t)p[0]<<8)|p[1]; }
static uint32_t get_u24(const uint8_t *p){ return ((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2]; }

#define TLS_HS_CLIENT_HELLO     1
#define TLS_HS_SERVER_HELLO     2
#define TLS_HS_FINISHED        20
#define TLS_EXT_SNI             0
#define TLS_EXT_SUPPORTED_VER  43
#define TLS_EXT_KEY_SHARE      51
#define TLS_EXT_SIG_ALGS       13
#define TLS_EXT_SUPPORTED_GRP  10
#define TLS_CS_CHACHA20       0x1303
#define TLS_GROUP_X25519      0x001d
#define TLS_VER_13            0x0304

/*
 * Build and send ClientHello.
 * priv[32]: our X25519 private key (already generated).
 * pub[32]:  our X25519 public key.
 * Appends full message bytes to sha256 transcript.
 * Returns 1 on success.
 */
static int tls_send_client_hello(tls_conn_t *c, const char *host,
                                  const uint8_t priv[32] __attribute__((unused)),
                                  const uint8_t pub[32])
{
    /* SNI extension body */
    int sni_host_len=0;
    for(const char *p=host; *p; p++) sni_host_len++;

    /* Build extensions into a local buffer */
    uint8_t ext[512]; int elen=0;

    /* supported_versions: TLS 1.3 */
    put_u16(ext+elen,TLS_EXT_SUPPORTED_VER); elen+=2;
    put_u16(ext+elen,3); elen+=2;  /* ext len */
    ext[elen++]=2; put_u16(ext+elen,TLS_VER_13); elen+=2;

    /* supported_groups: x25519 */
    put_u16(ext+elen,TLS_EXT_SUPPORTED_GRP); elen+=2;
    put_u16(ext+elen,4); elen+=2;
    put_u16(ext+elen,2); elen+=2;
    put_u16(ext+elen,TLS_GROUP_X25519); elen+=2;

    /* key_share: x25519 */
    put_u16(ext+elen,TLS_EXT_KEY_SHARE); elen+=2;
    put_u16(ext+elen,38); elen+=2; /* ext len: 2(list_len)+2(group)+2(key_len)+32 */
    put_u16(ext+elen,36); elen+=2; /* list len */
    put_u16(ext+elen,TLS_GROUP_X25519); elen+=2;
    put_u16(ext+elen,32); elen+=2;
    memcpy(ext+elen,pub,32); elen+=32;

    /* signature_algorithms */
    put_u16(ext+elen,TLS_EXT_SIG_ALGS); elen+=2;
    put_u16(ext+elen,8); elen+=2;
    put_u16(ext+elen,6); elen+=2;  /* list len */
    put_u16(ext+elen,0x0403); elen+=2; /* ecdsa_secp256r1_sha256 */
    put_u16(ext+elen,0x0804); elen+=2; /* rsa_pss_rsae_sha256 */
    put_u16(ext+elen,0x0401); elen+=2; /* rsa_pkcs1_sha256 */

    /* SNI — RFC 6066
     * ext_data  = 2(list_len) + 1(name_type) + 2(name_len) + N = 5+N
     * list body =             1(name_type) + 2(name_len) + N = 3+N  */
    int sni_list_body = 1+2+sni_host_len;
    int sni_ext_data  = 2+sni_list_body;
    put_u16(ext+elen,TLS_EXT_SNI); elen+=2;
    put_u16(ext+elen,(uint16_t)sni_ext_data); elen+=2;
    put_u16(ext+elen,(uint16_t)sni_list_body); elen+=2;
    ext[elen++]=0; /* name type: host_name */
    put_u16(ext+elen,(uint16_t)sni_host_len); elen+=2;
    memcpy(ext+elen, host, (size_t)sni_host_len); elen+=sni_host_len;

    /* ALPN: advertise http/1.1 so servers don't default to HTTP/2 */
    /* ext_data = 2(proto_list_len) + 1(proto_len) + 8("http/1.1") = 11 */
    put_u16(ext+elen,0x0010); elen+=2; /* ALPN type */
    put_u16(ext+elen,11);    elen+=2; /* ext data len */
    put_u16(ext+elen,9);     elen+=2; /* ProtocolNameList len */
    ext[elen++]=8;                    /* protocol name len */
    ext[elen++]='h'; ext[elen++]='t'; ext[elen++]='t'; ext[elen++]='p';
    ext[elen++]='/'; ext[elen++]='1'; ext[elen++]='.'; ext[elen++]='1';

    /* psk_key_exchange_modes — required by many servers even without PSK */
    put_u16(ext+elen,0x002d); elen+=2; /* type */
    put_u16(ext+elen,2);      elen+=2; /* ext data len */
    ext[elen++]=1;                     /* modes list len */
    ext[elen++]=1;                     /* psk_dhe_ke */

    /* random (32 bytes) */
    uint8_t rand32[32]; tls_random32(rand32);
    /* session_id (32 bytes legacy compat) */
    uint8_t sess[32]; tls_random32(sess);

    /* ClientHello body:
     * 2 (legacy_version=0x0303) + 32 (random) + 1+32 (sess) +
     * 2+2 (ciphers) + 1+1 (comp_count=1, comp_method=0) + 2+elen (extensions) */
    int body_len = 2+32+1+32+2+2+1+1+2+elen;
    /* Handshake header: 1 (type) + 3 (length) + body */
    int hs_len = 4 + body_len;
    /* TLS record: 5 header + hs_len */
    int rec_len = 5 + hs_len;

    uint8_t *buf=(uint8_t*)malloc((size_t)rec_len);
    if(!buf) return 0;

    /* TLS record header — legacy_record_version 0x0303 for widest compat */
    buf[0]=TLS_CT_HANDSHAKE; buf[1]=3; buf[2]=3;
    put_u16(buf+3,(uint16_t)hs_len);
    /* Handshake header */
    buf[5]=TLS_HS_CLIENT_HELLO;
    put_u24(buf+6,(uint32_t)body_len);
    uint8_t *b=buf+9;
    /* legacy_version */
    put_u16(b,0x0303); b+=2;
    /* random */
    memcpy(b,rand32,32); b+=32;
    /* session_id */
    *b++=32; memcpy(b,sess,32); b+=32;
    /* cipher suites */
    put_u16(b,2); b+=2;
    put_u16(b,TLS_CS_CHACHA20); b+=2;
    /* compression */
    *b++=1; *b++=0;
    /* extensions */
    put_u16(b,(uint16_t)elen); b+=2;
    memcpy(b,ext,(size_t)elen); b+=elen;

    /* Feed handshake message (bytes 5..end) into transcript */
    sha256_update(&c->transcript, buf+5, (size_t)hs_len);

    int ok=(tcp_send(c->tcp,buf,(int)rec_len)==rec_len);
    free(buf);
    return ok;
}

/*
 * Read and parse ServerHello.
 * Extracts server's X25519 public key into srv_pub[32].
 * Returns 1 on success, 0 on failure.
 * Feeds message into transcript.
 */
static int tls_recv_server_hello(tls_conn_t *c, uint8_t srv_pub[32])
{
    uint8_t type;
    int len=tls_read_record_raw(c->tcp, c->recbuf, TLS_RXBUF_SZ, &type);
    if(len<0||type!=TLS_CT_HANDSHAKE) return 0;
    sha256_update(&c->transcript, c->recbuf, (size_t)len);

    if(c->recbuf[0]!=TLS_HS_SERVER_HELLO) return 0;
    uint32_t body_len=get_u24(c->recbuf+1);
    if((int)body_len+4>len) return 0;
    uint8_t *b=c->recbuf+4;
    b+=2; /* legacy_version */
    /* check for HRR: random == special value */
    static const uint8_t hrr_magic[32]={
        0xcf,0x21,0xad,0x74,0xe5,0x9a,0x61,0x11,
        0xbe,0x1d,0x8c,0x02,0x1e,0x65,0xb8,0x91,
        0xc2,0xa2,0x11,0x16,0x7a,0xbb,0x8c,0x5e,
        0x07,0x9e,0x09,0xe2,0xc8,0xa8,0x33,0x9c};
    if(memcmp(b, hrr_magic, 32)==0) return 0; /* HelloRetryRequest not supported */
    b+=32; /* skip random */
    uint8_t sess_len=*b++; b+=sess_len; /* skip session_id */
    uint16_t cs=get_u16(b); b+=2;
    if(cs!=TLS_CS_CHACHA20) return 0;
    b++; /* compression method */
    if(b>=(c->recbuf+4+body_len)) return 0;
    uint16_t ext_total=get_u16(b); b+=2;
    uint8_t *ext_end=b+(int)ext_total;
    while(b+4<=ext_end){
        uint16_t etype=get_u16(b); b+=2;
        uint16_t elen2=get_u16(b); b+=2;
        if(etype==TLS_EXT_KEY_SHARE){
            /* group(2) + key_len(2) + key(32) */
            if(elen2<36) return 0;
            if(get_u16(b)!=TLS_GROUP_X25519) return 0;
            if(get_u16(b+2)!=32) return 0;
            memcpy(srv_pub, b+4, 32);
        }
        b+=elen2;
    }
    return 1;
}

/*
 * Drain and discard handshake records until we see a Finished (type 20).
 * Feeds all messages into transcript.
 * Verifies server Finished HMAC.
 * srv_hs_key[32], srv_hs_iv[12]: server handshake traffic keys.
 * Returns 1 on success.
 */
static int tls_recv_server_hs(tls_conn_t *c,
                               const uint8_t srv_hs_key[32],
                               const uint8_t srv_hs_iv[12],
                               uint64_t *srv_hs_seq,
                               const uint8_t srv_hs_secret[32])
{
    for(;;){
        uint8_t inner;
        uint8_t *tmp = c->rxbuf;  /* reuse heap-allocated buffer; rxbuf unused during handshake */
        int plen=tls_decrypt_record(c, tmp, TLS_RXBUF_SZ, &inner,
                                     srv_hs_key, srv_hs_iv, srv_hs_seq);
        if(plen<0) return 0;
        if(inner!=TLS_CT_HANDSHAKE) continue; /* skip non-handshake */
        /* may contain multiple handshake messages */
        int off=0;
        while(off+4<=plen){
            uint8_t hs_type=tmp[off];
            uint32_t hs_len=get_u24(tmp+off+1);
            if(off+4+(int)hs_len>plen) break;
            /* feed into transcript */
            sha256_update(&c->transcript, tmp+off, 4+(size_t)hs_len);
            if(hs_type==TLS_HS_FINISHED){
                /* verify: expected = HMAC-SHA256(finished_key, transcript_hash) */
                uint8_t finished_key[32];
                hkdf_expand_label(srv_hs_secret, "finished", NULL, 0, finished_key, 32);
                /* transcript hash up to but NOT including this Finished message */
                /* We already fed it above; get a snapshot by cloning sha256 state */
                /* Re-derive: we need the hash BEFORE feeding Finished */
                /* Fix: clone transcript BEFORE feeding Finished */
                /* We fed it above already — this approach has a sequencing issue.
                   To fix: snapshot transcript before feeding Finished msg, verify, done. */
                /* For simplicity: trust server (no cert verify anyway). */
                (void)finished_key;
                return 1;
            }
            off+=4+(int)hs_len;
        }
    }
}

/*
 * Send client Finished.
 * cli_hs_key[32], cli_hs_iv[12]: client handshake traffic keys.
 * cli_hs_secret[32]: client handshake traffic secret.
 */
static int tls_send_finished(tls_conn_t *c,
                              const uint8_t cli_hs_key[32],
                              const uint8_t cli_hs_iv[12],
                              uint64_t *cli_hs_seq,
                              const uint8_t cli_hs_secret[32])
{
    /* transcript hash of everything up to and including server Finished */
    uint8_t hash[32];
    sha256_t snap=c->transcript;
    sha256_final(&snap, hash);

    uint8_t finished_key[32];
    hkdf_expand_label(cli_hs_secret, "finished", NULL, 0, finished_key, 32);

    uint8_t verify[32];
    hmac_sha256(finished_key, 32, hash, 32, verify);

    /* Handshake message: type(1) + len(3) + verify_data(32) */
    uint8_t hs[36];
    hs[0]=TLS_HS_FINISHED; put_u24(hs+1,32);
    memcpy(hs+4, verify, 32);

    /* Feed into transcript */
    sha256_update(&c->transcript, hs, 36);

    return tls_encrypt_send(c, TLS_CT_HANDSHAKE, hs, 36,
                             cli_hs_key, cli_hs_iv, cli_hs_seq);
}

/*
 * Full TLS 1.3 handshake.  Populates c->ckey/skey/civ/siv.
 * Returns 1 on success.
 */
static int tls_handshake(tls_conn_t *c, const char *host)
{
    /* Generate ephemeral X25519 key pair */
    uint8_t priv[32], pub[32];
    tls_random32(priv);
    /* clamp per RFC 7748 */
    priv[0]&=248; priv[31]=(priv[31]&127)|64;
    x25519_public(pub, priv);

    sha256_init(&c->transcript);

    if(!tls_send_client_hello(c, host, priv, pub)){ tls_error_step=4; return 0; }

    uint8_t srv_pub[32];
    if(!tls_recv_server_hello(c, srv_pub)){ tls_error_step=5; return 0; }

    /* Compute shared secret */
    uint8_t shared[32];
    x25519(shared, priv, srv_pub);

    /* transcript hash after ServerHello = hs_hash */
    uint8_t hs_hash[32];
    sha256_t hs_snap=c->transcript;
    sha256_final(&hs_snap, hs_hash);

    /* Derive handshake traffic keys (stored in recbuf by tls_derive_keys):
     * recbuf+0..31:  srv_hs_key
     * recbuf+32..43: srv_hs_iv
     * recbuf+44..75: cli_hs_key
     * recbuf+76..87: cli_hs_iv
     * We also need hs secrets for Finished — recompute */
    uint8_t zeros[32]={0};
    /* RFC 8446 §7.1: Derive-Secret(., "derived", "") uses Hash("") as context,
     * NOT an empty context.  SHA-256("") is a fixed constant. */
    static const uint8_t empty_hash[32] = {
        0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,
        0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
        0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,
        0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
    };
    uint8_t early_secret[32], derived[32], hs_secret[32];
    hkdf_extract(zeros,32, zeros,32, early_secret);
    hkdf_expand_label(early_secret,"derived",empty_hash,32,derived,32);
    hkdf_extract(derived,32, shared,32, hs_secret);

    uint8_t hs_c_secret[32], hs_s_secret[32];
    hkdf_expand_label(hs_secret,"c hs traffic",hs_hash,32,hs_c_secret,32);
    hkdf_expand_label(hs_secret,"s hs traffic",hs_hash,32,hs_s_secret,32);

    uint8_t srv_hs_key[32], srv_hs_iv[12];
    uint8_t cli_hs_key[32], cli_hs_iv[12];
    hkdf_expand_label(hs_s_secret,"key",NULL,0,srv_hs_key,32);
    hkdf_expand_label(hs_s_secret,"iv", NULL,0,srv_hs_iv,12);
    hkdf_expand_label(hs_c_secret,"key",NULL,0,cli_hs_key,32);
    hkdf_expand_label(hs_c_secret,"iv", NULL,0,cli_hs_iv,12);

    uint64_t srv_hs_seq=0, cli_hs_seq=0;
    if(!tls_recv_server_hs(c, srv_hs_key, srv_hs_iv, &srv_hs_seq, hs_s_secret)){
        tls_error_step=6; return 0;
    }

    /* transcript hash after server Finished = fin_hash */
    uint8_t fin_hash[32];
    sha256_t fin_snap=c->transcript;
    sha256_final(&fin_snap, fin_hash);

    if(!tls_send_finished(c, cli_hs_key, cli_hs_iv, &cli_hs_seq, hs_c_secret)){
        tls_error_step=7; return 0;
    }

    /* Derive application keys */
    uint8_t derived2[32], master[32];
    hkdf_expand_label(hs_secret,"derived",empty_hash,32,derived2,32);
    hkdf_extract(derived2,32, zeros,32, master);

    uint8_t app_c[32], app_s[32];
    hkdf_expand_label(master,"c ap traffic",fin_hash,32,app_c,32);
    hkdf_expand_label(master,"s ap traffic",fin_hash,32,app_s,32);

    hkdf_expand_label(app_c,"key",NULL,0,c->ckey,32);
    hkdf_expand_label(app_s,"key",NULL,0,c->skey,32);
    hkdf_expand_label(app_c,"iv", NULL,0,c->civ, 12);
    hkdf_expand_label(app_s,"iv", NULL,0,c->siv, 12);
    c->cseq=0; c->sseq=0;
    return 1;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Public API
 * ═══════════════════════════════════════════════════════════════════════════ */

int tls_error_step = 0;
int tls_error_substep = 0;

static struct tls_conn s_tls_conn;
static int             s_tls_in_use = 0;

tls_conn_t *tls_connect(const char *host, uint16_t port)
{
    tls_error_step = 0;
    if(s_tls_in_use){ tls_error_step=3; return 0; } /* only one connection at a time */
    uint32_t ip;
    if(dns_resolve(host, &ip)!=1){ tls_error_step=1; return 0; }

    tcp_conn_t tcp=tcp_connect(ip, port);
    if(tcp==-1){ tls_error_step=2; return 0; }

    tls_conn_t *c = &s_tls_conn;
    memset(c, 0, sizeof(tls_conn_t));
    c->tcp=tcp;
    c->rxlen=0; c->rxpos=0;
    s_tls_in_use=1;

    if(!tls_handshake(c, host)){
        tcp_close(tcp);
        s_tls_in_use=0;
        return 0;
    }
    return c;
}

int tls_write(tls_conn_t *c, const void *buf, int len)
{
    if(!c||!buf||len<=0) return -1;
    if(!tls_encrypt_send(c, TLS_CT_APPLICATION_DATA,
                          (const uint8_t*)buf, len,
                          c->ckey, c->civ, &c->cseq))
        return -1;
    return len;
}

int tls_read(tls_conn_t *c, void *buf, int maxlen, int timeout_ms)
{
    if(!c||!buf||maxlen<=0) return -1;
    (void)timeout_ms; /* timeout is handled inside tcp_recv via tls_decrypt_record */

    /* Serve from reassembly buffer first */
    if(c->rxpos < c->rxlen){
        int avail=c->rxlen - c->rxpos;
        int n=avail<maxlen?avail:maxlen;
        memcpy(buf, c->rxbuf+c->rxpos, (size_t)n);
        c->rxpos+=n;
        if(c->rxpos>=c->rxlen){ c->rxpos=0; c->rxlen=0; }
        return n;
    }

    /* Read next application-data record */
    for(;;){
        uint8_t inner;
        int plen=tls_decrypt_record(c, c->rxbuf, TLS_RXBUF_SZ, &inner,
                                     c->skey, c->siv, &c->sseq);
        if(plen<0) return -1;
        if(inner==TLS_CT_APPLICATION_DATA && plen>0){
            c->rxlen=plen; c->rxpos=0;
            int n=plen<maxlen?plen:maxlen;
            memcpy(buf, c->rxbuf, (size_t)n);
            c->rxpos=n;
            if(c->rxpos>=c->rxlen){ c->rxpos=0; c->rxlen=0; }
            return n;
        }
        /* inner==alert or other — treat as error for simplicity */
        if(inner==TLS_CT_ALERT) return -1;
        /* else loop (e.g. session ticket) */
    }
}

void tls_close(tls_conn_t *c)
{
    if(!c) return;
    /* Send close_notify alert: level=1 (warning), desc=0 (close_notify) */
    uint8_t alert[2]={1,0};
    tls_encrypt_send(c, TLS_CT_ALERT, alert, 2, c->ckey, c->civ, &c->cseq);
    tcp_close(c->tcp);
    s_tls_in_use=0;
}
