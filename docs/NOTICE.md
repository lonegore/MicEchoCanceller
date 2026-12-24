# Mic Echo Canceller 1.2.4

Source and build instructions: https://github.com/lonegore/MicEchoCanceller/tree/v1.2.4

This program is free software under the GNU Affero General Public License, version 3 only. It is distributed without warranty. See `LICENSE`. The release includes the corresponding source kit, including both dependency archives. The Windows ZIP includes third-party notices under `licenses/`.

- [JUCE 8.0.8](https://github.com/juce-framework/JUCE/tree/d6181bde38d858c283c3b7bf699ce6340c050b5d) is used under AGPLv3. Its bundled Steinberg VST3 SDK is used under GPLv3. See section 13 of both licenses for the terms of combining these components. VST is a trademark of Steinberg Media Technologies GmbH.
- [WebRTC AEC3 extraction](https://github.com/Enaium/webrtc-aec3/tree/4252234fc2101396d30820ada8c9fc28050cc697): copyright (c) 2011, The WebRTC project authors. All rights reserved. BSD 3-Clause. `src/cmake/WebRTC.cmake` adjusts MSVC SIMD access and adds hooks for per-instance tuning and speech protection at build time. The archive is unchanged.
- This software is based in part on the work of the Independent JPEG Group. Other bundled components include HarfBuzz, SheenBidi, libpng, zlib and JsonCpp. Their license texts and copyright notices accompany the binary.
- WebRTC includes portions of [Takuya Ooura's FFT package](https://www.kurims.kyoto-u.ac.jp/~ooura/fft.html): Copyright Takuya OOURA, 1996-2001. You may use, copy, modify and distribute this code for any purpose (include commercial use) and without fee. Please refer to this package when you modify this code.
