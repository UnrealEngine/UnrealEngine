You need msys and yasm to build libvpx on Windows.

Msys can be downloaded from here:
http://www.mingw.org/wiki/Getting_Started

and Yasm from here:
https://yasm.tortall.net/

You don't need to install any compiler, just base environment.

1) From the msys shell run GenerateVSSolution.sh which will generate Visual Studio 2015 solution (compatible with 2017) inside Temp\libvpx-x.x.x directory.
2) Copy downloaded Yasm binary to Temp\libvpx-x.x.x and rename it to "yasm.exe"
3) Finally, build vpx project in Release configuration from the solution, which will generate vpxmd.lib inside Temp\libvpx-x.x.x\x64\Release directory.


NOTE: NEON will fail to compile! Make these changes (I didn't know how to make a patch)

In fdct4x4_neon.c:
in the function: vpx_highbd_fdct4x4_neon
Replace
  static const int32x4_t const_1000 = { 1, 0, 0, 0 };
With  
  static const int32_t const_1000_init[4] = { 1, 0, 0, 0 };
  const int32x4_t const_1000 = vld1q_s32(const_1000_init);


In vp9_diamong_search_sad_neon.c:

Replace all instances of:
  defined(__aarch64__)
With 
  defined(__aarch64__) || defined(_M_ARM64)

Replace:
  int16_t __attribute__((aligned(16))) rowcol[8];
With:
  __declspec(align(16)) int16_t rowcol[8];
