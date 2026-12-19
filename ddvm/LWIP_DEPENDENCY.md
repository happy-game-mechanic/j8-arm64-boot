# lwIP dependency pin

DDVM uses the upstream lwIP 2.2.1 release as its guest IPv4/TCP/IP foundation.

- Upstream: https://github.com/lwip-tcpip/lwip
- Release tag: `STABLE-2_2_1_RELEASE`
- Immutable commit: `77dcd25a72509eb83f72b033d219b1d40cd8eb95`
- License: BSD 3-Clause; preserve the upstream `COPYING` notice in distributions.
- Checkout path: `ddvm/third_party/lwip`

The source archive used by the existing CI workflows does not include Git submodule
contents. Those workflows therefore clone this exact commit explicitly after
extracting the DroidDiag source archive. The source checkout is pinned by commit
rather than a moving branch or tag.

This commit establishes dependency provenance and reproducible checkout only. It
does not yet enable lwIP in the guest kernel or claim guest Internet connectivity.
