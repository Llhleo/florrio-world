#pragma once

#include "cf6185d2_snapshot.hpp"

namespace florr::wire::candidate::cf6185d2 {

// Actual cf6185d2 can queue discovery and its environment metadata before
// consuming the profile frame. Only accept the observed complete alternate
// ordering (compared with 30 then 83); no ambiguous prefixes are acknowledged.
inline bool reordered_guest_opening(std::span<const std::uint8_t> bytes) {
  if (bytes.empty() || bytes.size()>8192) return false;
  try {
    Reader envelope(bytes);
    if (envelope.u8()!=1 || envelope.varuint()!=1) return false;
    const auto tail=envelope.take(envelope.remaining());
    Codec::Bytes reliable(tail.begin(),tail.end());
    transform_reliable_payload(reliable);
    Reader in(reliable);
    if (in.varuint()!=1 || in.varuint()!=83) return false;
    (void)in.take(2);
    for (unsigned i=0;i<3;++i) (void)in.cstring(1024);
    if (in.varuint()!=2 || in.varuint()!=10) return false;
    const auto size=in.varuint();
    if (size>4096) return false;
    (void)in.take(size);
    if (in.u8()>1 || in.varuint()>65535) return false;
    (void)in.take(8);
    return in.varuint()==3 && in.varuint()==30 && in.empty();
  } catch (const core::ByteError&) {
    return false;
  }
}

}  // namespace florr::wire::candidate::cf6185d2
