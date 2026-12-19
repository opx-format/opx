#include "sha256_blocks.hpp"
#include <array>
#include <bit>

#if defined(OPX_SHA256_X86) && OPX_SHA256_X86 && !defined(OPX_DISABLE_SHA_ACCELERATION)
#define OPX_SHA256_USE_X86 1
#include <cpuid.h>
#include <immintrin.h>
#else
#define OPX_SHA256_USE_X86 0
#endif

namespace opx::detail {
namespace {
// FIPS 180-4 sections 4.2.2/6.2.2. Input message words are big-endian;
// this is hash arithmetic, not the OPX little-endian payload layout.
constexpr std::array<std::uint32_t, 64> k{
    0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
    0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
    0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
    0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
    0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
    0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
    0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
    0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U};
std::uint32_t word(const std::uint8_t* p) noexcept {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

#if OPX_SHA256_USE_X86
bool x86_available() noexcept {
    unsigned a=0,b=0,c=0,d=0;
    if (__get_cpuid_max(0,nullptr)<7 || !__get_cpuid(1,&a,&b,&c,&d)) return false;
    const auto leaf1=c;
    if (!__get_cpuid_count(7,0,&a,&b,&c,&d)) return false;
    return sha256_x86_features(leaf1,b);
}
__attribute__((target("sha,ssse3")))
void x86_blocks(std::uint32_t* state, const std::uint8_t* input, std::size_t blocks) noexcept {
    // SHA256RNDS2 carries A/B/E/F and C/D/G/H in separate XMM registers.
    // Pack lanes explicitly so no SSE4.1 blend or aligned input is required.
    std::array<std::uint32_t,4> left{state[5],state[4],state[1],state[0]};
    std::array<std::uint32_t,4> right{state[7],state[6],state[3],state[2]};
    auto abef=_mm_loadu_si128(reinterpret_cast<const __m128i*>(left.data()));
    auto cdgh=_mm_loadu_si128(reinterpret_cast<const __m128i*>(right.data()));
    const auto endian=_mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    for (std::size_t block=0;block<blocks;++block,input+=64) {
        const auto before_abef=abef, before_cdgh=cdgh;
        __m128i message[4];
        for (unsigned i=0;i<4;++i)
            message[i]=_mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+16*i)),endian);
#pragma GCC unroll 16
        for (unsigned group=0;group<16;++group) {
            const unsigned j=group&3;
            if (group>=4) {
                const auto adjacent=_mm_alignr_epi8(message[(j+3)&3],message[(j+2)&3],4);
                message[j]=_mm_sha256msg2_epu32(_mm_add_epi32(
                    _mm_sha256msg1_epu32(message[j],message[(j+1)&3]),adjacent),message[(j+3)&3]);
            }
            auto rounds=_mm_add_epi32(message[j],_mm_loadu_si128(reinterpret_cast<const __m128i*>(k.data()+4*group)));
            cdgh=_mm_sha256rnds2_epu32(cdgh,abef,rounds);
            rounds=_mm_shuffle_epi32(rounds,0x0e);
            abef=_mm_sha256rnds2_epu32(abef,cdgh,rounds);
        }
        abef=_mm_add_epi32(abef,before_abef);
        cdgh=_mm_add_epi32(cdgh,before_cdgh);
    }
    _mm_storeu_si128(reinterpret_cast<__m128i*>(left.data()),abef);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(right.data()),cdgh);
    state[0]=left[3]; state[1]=left[2]; state[2]=right[3]; state[3]=right[2];
    state[4]=left[1]; state[5]=left[0]; state[6]=right[1]; state[7]=right[0];
}
#endif
struct Backend {
    void (*compress)(std::uint32_t*,const std::uint8_t*,std::size_t) noexcept;
    std::string_view name;
};
const Backend& backend() noexcept {
    static const Backend selected=[]() noexcept -> Backend {
#if OPX_SHA256_USE_X86
        if (x86_available()) return {x86_blocks,"x86_sha"};
#endif
        return {sha256_portable_blocks,"portable"};
    }();
    return selected;
}
}
bool sha256_x86_features(std::uint32_t leaf1_ecx,std::uint32_t leaf7_ebx) noexcept {
    return (leaf1_ecx&(1U<<9)) && (leaf7_ebx&(1U<<29));
}
bool sha256_x86_compiled() noexcept { return OPX_SHA256_USE_X86!=0; }
std::string_view sha256_backend_name() noexcept { return backend().name; }
void sha256_portable_blocks(std::uint32_t* state,const std::uint8_t* input,std::size_t blocks) noexcept {
    for (std::size_t block=0;block<blocks;++block,input+=64) {
        std::array<std::uint32_t,64> w{};
        for (unsigned i=0;i<16;++i) w[i]=word(input+i*4);
        for (unsigned i=16;i<64;++i) {
            const auto a=w[i-15],b=w[i-2];
            w[i]=w[i-16]+(std::rotr(a,7)^std::rotr(a,18)^(a>>3))+w[i-7]+(std::rotr(b,17)^std::rotr(b,19)^(b>>10));
        }
        auto a=state[0],b=state[1],c=state[2],d=state[3],e=state[4],f=state[5],g=state[6],h=state[7];
        for (unsigned i=0;i<64;++i) {
            const auto t1=h+(std::rotr(e,6)^std::rotr(e,11)^std::rotr(e,25))+((e&f)^(~e&g))+k[i]+w[i];
            const auto t2=(std::rotr(a,2)^std::rotr(a,13)^std::rotr(a,22))+((a&b)^(a&c)^(b&c));
            h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
        }
        state[0]+=a;state[1]+=b;state[2]+=c;state[3]+=d;
        state[4]+=e;state[5]+=f;state[6]+=g;state[7]+=h;
    }
}
void sha256_compress_blocks(std::uint32_t* state,const std::uint8_t* input,std::size_t blocks) noexcept {
    if (blocks) backend().compress(state,input,blocks);
}
}
