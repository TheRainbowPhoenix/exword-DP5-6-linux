# Experimental physical CN / JP candidates
Base: dp5-lowmem 6f5dcb19bc373b545a8864f73c0fa4aec6ce5255. This is a draft engineering change, not installable firmware.

* XD-D6600 (CN): owner reports 16 MiB. Candidate 0x0c800000..0x0cb00000 staging, 16 MiB Linux memory, file-backed X11 plus sh4cc/shlink/cc and mQuickJS on SD. No USB networking or SD writes by default.
* XD-A8500 (JP): owner reports 8 MiB. Only use 0x0c700000..0x0c800000 of Neptune's reported 3 MiB arena. Minimal BusyBox first: a desktop kernel may exceed the 0xdf000-byte compressed image limit.
* ROM signature provenance: [Neptune d01.c](https://github.com/TheRainbowPhoenix/NTOS_SH4/blob/neptune/boot/ntldr/exword/d01.c). Those signatures and arenas are not a physical Linux boot test. The candidate gate also requires the existing SH7305 CPU tuple; if actual readings differ, it must refuse.
* The physical loader build intentionally returns before writing staging memory. It does NOT enable DP5_HW_STAGE_VERIFIED. Do not enable that macro without verifying the model-specific dispatcher, free memory reservation, RAM aliasing (especially D6600 upper RAM), LCD/KEYSC/TMU and SDHI configuration. A build or static layout check alone is not adequate.
* Build after preparing the existing Buildroot toolchain:
  `bash tools/build-dp5-physical-candidate.sh d6600`
  or `bash tools/build-dp5-physical-candidate.sh a8500`.
  Bare-metal compiler: `DP5_HW=d6600 bash tools/build-exqlem-loader.sh build/loader-d6600` (or a8500); despite historical script name, this selects the guarded physical variant and not DP5_EXQLEM.
* CN metadata uses diction.htm, infdpcn3.htm, infgtcn3.htm; JP uses diction.htm, infodp5.htm, infogt5.htm. All CRLF. See [templates](https://github.com/TheRainbowPhoenix/exword-xd-a8500-TEST/tree/main/html). Do not use the emulator D01 or emulator kernel. The candidate workflow produces regional metadata only alongside a guarded, non-bootable D01; do not install it. A boot-enabled physical package is intentionally not produced.
* Next: collect read-only real-device PVR/CVR/PRR, dispatcher/service table fingerprint and memory map; confirm free staging (not merely RAM capacity) and a reset recovery path. Then test minimal boot, keys, SD reads, sh4cc compile/run, desktop, USB separately. No flash writes.

The draft candidate workflow cross-compiles both guarded loaders and the two physical kernels, runs host gate tests, and uploads build-only evidence. It does not claim a hardware boot. The D6600 app tree contains the existing development profile's compiler/linker and mQuickJS packages, not an embedded Java VM.

An optional `DP5_A8500_DESKTOP=1 bash tools/build-dp5-physical-candidate.sh a8500` builds an 8 MiB storage X11 candidate, but it must pass the same 0xdf000 compressed limit. No assumption that it fits; a failed check means no candidate kernel is copied. Run minimal first.

## Full RAM takeover and CI packaging fix
Linux uses the entire physical RAM range (D6600 0x0c000000–0x0cffffff, A8500 0x0c000000–0x0c7fffff). The loader's temporary compressed-image/stub staging area exists only while stock firmware is active and during decompression. It is not reserved in Linux memblock; normal kernel, framebuffer/DMA and allocator overhead still reduce MemTotal. Full takeover does not establish which addresses stock firmware can safely overwrite *before* takeover. The build asserts both CONFIG_MEMORY_START and the full CONFIG_MEMORY_SIZE. The loader guard remains pending real hardware evidence.

The Hollyhock cross compiler image lacks python3. CI now runs the same compile-only mode as the established emulator workflow, uploads intermediate ELF/text/data/symbol artifacts, and generates the D01 and regional metadata on Ubuntu. Previous A8500 candidate CI run 50155760015 passed the physical layout check (868384-byte zImage, 89072 bytes before stub after decompressor heap). This is build evidence only.
