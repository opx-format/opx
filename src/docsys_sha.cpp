#include "docsys_sha.hpp"
#include "sha256_blocks.hpp"
#include <algorithm>

namespace opx {
void Sha256::block(const std::uint8_t* input) noexcept {
    detail::sha256_compress_blocks(state_.data(),input,1);
}
void Sha256::update(std::span<const std::uint8_t> input) {
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max() / 8;
    if (input.size() > maximum - bytes_) throw std::length_error("SHA-256 message exceeds its 64-bit bit-length field.");
    bytes_ += input.size();
    if (tail_size_) {
        const auto n=std::min<std::size_t>(64-tail_size_,input.size());
        std::copy_n(input.begin(),n,tail_.begin()+tail_size_); tail_size_+=static_cast<std::uint32_t>(n); input=input.subspan(n);
        if (tail_size_==64) { block(tail_.data()); tail_size_=0; }
    }
    const auto blocks=input.size()/64;
    if (blocks) {
        detail::sha256_compress_blocks(state_.data(),input.data(),blocks);
        input=input.subspan(blocks*64);
    }
    if (!input.empty()) { std::copy(input.begin(),input.end(),tail_.begin()); tail_size_=static_cast<std::uint32_t>(input.size()); }
}
Sha256Digest Sha256::checksum() const noexcept {
    auto copy=*this;
    copy.tail_[copy.tail_size_++]=0x80;
    if (copy.tail_size_>56) {
        std::fill(copy.tail_.begin()+copy.tail_size_,copy.tail_.end(),0); copy.block(copy.tail_.data()); copy.tail_size_=0;
    }
    std::fill(copy.tail_.begin()+copy.tail_size_,copy.tail_.begin()+56,0);
    const auto bits=bytes_*8;
    for (unsigned i=0;i<8;++i) copy.tail_[63-i]=static_cast<std::uint8_t>(bits>>(i*8));
    copy.block(copy.tail_.data());
    Sha256Digest result{};
    for (unsigned i=0;i<8;++i) for (unsigned j=0;j<4;++j)
        result[i*4+j]=static_cast<std::uint8_t>(copy.state_[i]>>(24-j*8));
    return result;
}
std::string sha256_hex(const Sha256Digest& digest) {
    constexpr char digits[]="0123456789abcdef"; std::string result(64,'0');
    for (std::size_t i=0;i<digest.size();++i) { result[2*i]=digits[digest[i]>>4]; result[2*i+1]=digits[digest[i]&15]; }
    return result;
}
}
