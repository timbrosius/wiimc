BearSSL, used by WiiMC (Tim's build) for https.

Source: https://www.bearssl.org/ (copied from the GitHub mirror
https://github.com/status-im/BearSSL, branch master, upstream commit
7bea48e, 2026-04-06).
Licence: MIT, see LICENSE.txt.

Only inc/ and src/ are included, unchanged. Makefile.wii builds libbearssl.a
for the Wii; the main Makefile runs it before linking.
