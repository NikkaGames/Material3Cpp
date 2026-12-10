# Material Color Utilities

Source: https://github.com/material-foundation/material-color-utilities

Pinned commit: `194144d75ed7d34f06264a625e086db81a7ab9aa`

C++ dependency closure for `SchemeTonalSpot`; Apache-2.0 license is in LICENSE. Original upstream file digests are in SHA256SUMS. Includes CAM16/HCT, tonal palettes, contrast, and dynamic color roles.

Local change: `cpp/utils/utils.cc` replaces Abseil's hexadecimal string formatting with `std::snprintf` using the same lowercase, unpadded unsigned format. This removes the sole Abseil dependency; color algorithms are unchanged. That file's original digest in SHA256SUMS intentionally identifies the upstream version.
