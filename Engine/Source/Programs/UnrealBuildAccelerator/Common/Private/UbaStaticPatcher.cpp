// Copyright Epic Games, Inc. All Rights Reserved.

#if PLATFORM_LINUX

#include "UbaStaticPatcher.h"
#include "UbaFileAccessor.h"
#include "UbaLogger.h"
#include "UbaPlatform.h"
#include <string.h>
#if !PLATFORM_WINDOWS
#include <sys/stat.h>
#endif

namespace uba
{
	// ELF64 little-endian layout constants — enough to patch x86_64 binaries
	// without pulling in <elf.h>, which isn't portable across our host
	// platforms.
	namespace ElfX64
	{
		constexpr u8  ElfMagic[4]    = { 0x7F, 'E', 'L', 'F' };
		constexpr u8  ElfClass64     = 2;
		constexpr u8  ElfData2Lsb    = 1;
		constexpr u16 EmX86_64       = 62;

		constexpr u32 PtLoad         = 1;
		constexpr u32 PtInterp       = 3;

		constexpr u32 PfX            = 1;
		constexpr u32 PfW            = 2;
		constexpr u32 PfR            = 4;

		constexpr u32 ShtSymtab      = 2;
		constexpr u32 ShtStrtab      = 3;

		// ELF64 header field offsets
		constexpr u64 OffEiClass     = 4;
		constexpr u64 OffEiData      = 5;
		constexpr u64 OffEMachine    = 18;
		constexpr u64 OffEEntry      = 24;
		constexpr u64 OffEPhoff      = 32;
		constexpr u64 OffEShoff      = 40;
		constexpr u64 OffEPhentsize  = 54;
		constexpr u64 OffEPhnum      = 56;
		constexpr u64 OffEShentsize  = 58;
		constexpr u64 OffEShnum      = 60;

		constexpr u64 PhdrEntSize    = 56;   // sizeof(Elf64_Phdr)
		constexpr u64 ShdrEntSize    = 64;   // sizeof(Elf64_Shdr)
		constexpr u64 SymEntSize     = 24;   // sizeof(Elf64_Sym)

		// Elf64_Shdr offsets (sh_name, sh_type, sh_flags, sh_addr, sh_offset,
		// sh_size, sh_link, sh_info, sh_addralign, sh_entsize)
		constexpr u64 ShOffType      = 4;
		constexpr u64 ShOffOffset    = 24;
		constexpr u64 ShOffSize      = 32;
		constexpr u64 ShOffLink      = 40;

		// Elf64_Sym offsets (st_name, st_info, st_other, st_shndx, st_value, st_size)
		constexpr u64 SymOffName     = 0;
		constexpr u64 SymOffValue    = 8;

		constexpr u64 Page           = 0x1000;

		// Layout of an Elf64_Phdr (little-endian, packed):
		//   u32 p_type
		//   u32 p_flags
		//   u64 p_offset
		//   u64 p_vaddr
		//   u64 p_paddr
		//   u64 p_filesz
		//   u64 p_memsz
		//   u64 p_align
	}

	// Sentinel placed inside UbaStaticStub.S that the patcher
	// rewrites to the target's original e_entry at injection time.
	// Must match the one in the stub source.
	constexpr u64 StubOriginalEntrySentinel = 0xDEADBEEFCAFEBABEULL;

	// 16-byte sentinel pair the patcher replaces in the stub blob to bake
	// in the VA of internal/runtime/syscall.Syscall6. The first word is
	// rewritten with the real address; the second is a magic guard that
	// disambiguates the actual variable from incidental 8-byte matches
	// (e.g. compile-time comparison immediates).
	constexpr u64 StubSyscall6Sentinel = 0xDEADBEEFC0FFEE00ULL;
	constexpr u64 StubSyscall6Guard    = 0xFEEDFACE12345678ULL;

	// Second sentinel pair — for the Go runtime's direct exit_group entry.
	// `runtime.exit.abi0` is the low-level stub the Go scheduler calls when
	// a program finishes (it issues SYS_exit_group via an inline SYSCALL,
	// bypassing `internal/runtime/syscall.Syscall6`). Hooking it lets the
	// stub send MessageType_Exit before the kernel tears the process down.
	constexpr u64 StubExitSentinel     = 0xDEADBEEFEEEEE500ULL;
	constexpr u64 StubExitGuard        = 0xCAFEBABE87654321ULL;

	// Names of the Go symbols we look up.
	constexpr const char Syscall6SymbolName[] = "internal/runtime/syscall.Syscall6";
	constexpr const char ExitSymbolName[]     = "runtime.exit.abi0";

	// Offset of uba_detour_init within the stub blob. Guaranteed to be 0
	// by the stub layout (single .text function, placed first). If that
	// assumption changes, regenerate the blob and update this.
	constexpr u64 StubInitOffset = 0;

	namespace
	{
		inline u64 AlignUp(u64 x, u64 a) { return (x + a - 1) & ~(a - 1); }

		template<typename T>
		inline void ReadLE(const u8* data, u64 offset, T& out)
		{
			memcpy(&out, data + offset, sizeof(T));
		}
		template<typename T>
		inline void WriteLE(u8* data, u64 offset, T value)
		{
			memcpy(data + offset, &value, sizeof(T));
		}

		// Read entire file via FileAccessor memory-map into a plain buffer.
		// We need to grow the buffer with appended data, so we can't work
		// directly against the mmap — copy it out.
		bool ReadAll(Logger& logger, const tchar* path, Vector<u8>& out)
		{
			FileAccessor fa(logger, path);
			if (!fa.OpenMemoryRead())
				return false;
			out.resize(fa.GetSize());
			memcpy(out.data(), fa.GetData(), fa.GetSize());
			return true;
		}

		bool WriteAll(Logger& logger, const tchar* path, const u8* data, u64 size)
		{
			FileAccessor fa(logger, path);
			if (!fa.CreateWrite(false, DefaultAttributes(), size))
				return false;
			if (size && !fa.Write(data, size, 0, true))
				return false;
			return fa.Close();
		}

		// Walks the target ELF's section header table, finds SHT_SYMTAB,
		// iterates its Elf64_Sym entries, returns the st_value of the
		// symbol whose name matches `name`. Returns 0 if not found (no
		// symbol table, stripped binary, or name absent).
		//
		// Linked strtab is the one pointed at by symtab's sh_link.
		u64 FindSymbolValue(const u8* image, u64 imageSize, const char* name)
		{
			using namespace ElfX64;

			if (imageSize < 64)
				return 0;

			u64 eShoff = 0;
			u16 eShentsize = 0, eShnum = 0;
			ReadLE(image, OffEShoff,     eShoff);
			ReadLE(image, OffEShentsize, eShentsize);
			ReadLE(image, OffEShnum,     eShnum);
			if (eShoff == 0 || eShentsize != ShdrEntSize || eShnum == 0)
				return 0;
			if (eShoff + u64(eShnum) * ShdrEntSize > imageSize)
				return 0;

			// Find SHT_SYMTAB.
			u64 symtabOff = 0, symtabSize = 0;
			u32 symtabLink = 0;
			for (u16 i = 0; i < eShnum; ++i)
			{
				const u8* shdr = image + eShoff + u64(i) * ShdrEntSize;
				u32 shType = 0; u64 shOffset = 0, shSize = 0; u32 shLink = 0;
				ReadLE(shdr, ShOffType,   shType);
				ReadLE(shdr, ShOffOffset, shOffset);
				ReadLE(shdr, ShOffSize,   shSize);
				ReadLE(shdr, ShOffLink,   shLink);
				if (shType == ShtSymtab)
				{
					symtabOff  = shOffset;
					symtabSize = shSize;
					symtabLink = shLink;
					break;
				}
			}
			if (!symtabOff || !symtabSize)
				return 0;

			if (symtabLink >= eShnum)
				return 0;
			const u8* strShdr = image + eShoff + u64(symtabLink) * ShdrEntSize;
			u32 strType = 0; u64 strOffset = 0, strSize = 0;
			ReadLE(strShdr, ShOffType,   strType);
			ReadLE(strShdr, ShOffOffset, strOffset);
			ReadLE(strShdr, ShOffSize,   strSize);
			if (strType != ShtStrtab || strSize == 0)
				return 0;
			if (strOffset + strSize > imageSize || symtabOff + symtabSize > imageSize)
				return 0;

			const char* strtab = (const char*)(image + strOffset);
			u64 nameLen = 0; while (name[nameLen]) ++nameLen;

			for (u64 off = 0; off + SymEntSize <= symtabSize; off += SymEntSize)
			{
				const u8* sym = image + symtabOff + off;
				u32 stName = 0; u64 stValue = 0;
				ReadLE(sym, SymOffName,  stName);
				ReadLE(sym, SymOffValue, stValue);
				if (stName == 0 || stName >= strSize)
					continue;
				const char* nm = strtab + stName;
				// Bounded memcmp against symbol name; also verify the
				// strtab entry is null-terminated within [stName, strSize).
				if (stName + nameLen + 1 > strSize)
					continue;
				if (nm[nameLen] != 0)
					continue;
				bool match = true;
				for (u64 k = 0; k < nameLen; ++k) { if (nm[k] != name[k]) { match = false; break; } }
				if (match)
					return stValue;
			}
			return 0;
		}
	}

	bool IsStaticallyLinkedElf(Logger& logger, const tchar* path)
	{
		using namespace ElfX64;

		FileAccessor fa(logger, path);
		if (!fa.OpenMemoryRead(0, false))
			return false;

		const u8* data = fa.GetData();
		u64 size = fa.GetSize();

		if (size < 64)
			return false;
		if (memcmp(data, ElfMagic, sizeof(ElfMagic)) != 0)
			return false;
		if (data[OffEiClass] != ElfClass64 || data[OffEiData] != ElfData2Lsb)
			return false;

		u16 eMachine = 0;
		ReadLE(data, OffEMachine, eMachine);
		if (eMachine != EmX86_64)
			return false;

		u64 ePhoff = 0;
		u16 ePhentsize = 0, ePhnum = 0;
		ReadLE(data, OffEPhoff, ePhoff);
		ReadLE(data, OffEPhentsize, ePhentsize);
		ReadLE(data, OffEPhnum, ePhnum);
		if (ePhentsize != PhdrEntSize)
			return false;

		// Absence of PT_INTERP is the canonical "no dynamic linker involved"
		// marker. Dynamic ELFs always have PT_INTERP pointing at the loader.
		for (u16 i = 0; i < ePhnum; ++i)
		{
			u64 phdrOff = ePhoff + u64(i) * PhdrEntSize;
			if (phdrOff + sizeof(u32) > size)
				return false;
			u32 pType = 0;
			ReadLE(data, phdrOff, pType);
			if (pType == PtInterp)
				return false;
		}
		return true;
	}

	bool PatchStaticBinary(Logger& logger, const tchar* inputPath, const tchar* outputPath, const tchar* stubBlobPath)
	{
		using namespace ElfX64;

		Vector<u8> image;
		if (!ReadAll(logger, inputPath, image))
			return logger.Error(TC("Failed to read input ELF: %s"), inputPath);

		Vector<u8> blob;
		if (!ReadAll(logger, stubBlobPath, blob))
			return logger.Error(TC("Failed to read stub blob: %s"), stubBlobPath);

		// --- ELF header sanity ---------------------------------------------------
		if (image.size() < 64)
			return logger.Error(TC("Input too small to be ELF: %s"), inputPath);
		if (memcmp(image.data(), ElfMagic, sizeof(ElfMagic)) != 0)
			return logger.Error(TC("Not an ELF file: %s"), inputPath);
		if (image[OffEiClass] != ElfClass64)
			return logger.Error(TC("Only ELF64 supported: %s"), inputPath);
		if (image[OffEiData] != ElfData2Lsb)
			return logger.Error(TC("Only little-endian ELF supported: %s"), inputPath);

		u16 eMachine = 0;
		ReadLE(image.data(), OffEMachine, eMachine);
		if (eMachine != EmX86_64)
			return logger.Error(TC("Only x86_64 supported (got e_machine=%u): %s"), (u32)eMachine, inputPath);

		u64 eEntry = 0, ePhoff = 0;
		u16 ePhentsize = 0, ePhnum = 0;
		ReadLE(image.data(), OffEEntry, eEntry);
		ReadLE(image.data(), OffEPhoff, ePhoff);
		ReadLE(image.data(), OffEPhentsize, ePhentsize);
		ReadLE(image.data(), OffEPhnum, ePhnum);

		if (ePhentsize != PhdrEntSize)
			return logger.Error(TC("Unexpected e_phentsize %u"), (u32)ePhentsize);

		// --- Scan existing PHDRs: refuse dynamic ELFs, track highest VA ----------
		u64 maxVaddrEnd = 0;
		for (u16 i = 0; i < ePhnum; ++i)
		{
			u64 phdrOff = ePhoff + u64(i) * PhdrEntSize;
			if (phdrOff + PhdrEntSize > image.size())
				return logger.Error(TC("Corrupt PHDR table"));
			u32 pType = 0;
			u64 pVaddr = 0, pMemsz = 0;
			ReadLE(image.data(), phdrOff + 0,  pType);
			ReadLE(image.data(), phdrOff + 16, pVaddr);
			ReadLE(image.data(), phdrOff + 40, pMemsz);
			if (pType == PtInterp)
				return logger.Error(TC("%s is dynamically linked (PT_INTERP present) — use LD_PRELOAD path instead"), inputPath);
			if (pType == PtLoad)
			{
				u64 end = pVaddr + pMemsz;
				if (end > maxVaddrEnd)
					maxVaddrEnd = end;
			}
		}
		if (maxVaddrEnd == 0)
			return logger.Error(TC("No PT_LOAD segments in %s"), inputPath);

		// --- Locate the sentinel inside the blob ---------------------------------
		u64 sentinelOffset = 0;
		bool foundSentinel = false;
		for (u64 i = 0; i + sizeof(u64) <= blob.size(); ++i)
		{
			u64 v = 0;
			ReadLE(blob.data(), i, v);
			if (v == StubOriginalEntrySentinel)
			{
				sentinelOffset = i;
				foundSentinel = true;
				break;
			}
		}
		if (!foundSentinel)
			return logger.Error(TC("Sentinel 0xDEADBEEFCAFEBABE not found in %s — rebuild stub"), stubBlobPath);

		// --- Plan layout of the appended segment ---------------------------------
		//
		//   [original file] ... [pad to page] [new PHDRs] [blob bytes]
		//
		// The new PT_LOAD covers both the appended PHDRs and the blob.
		// e_phoff retargets to the new PHDR table; e_entry retargets to the
		// blob's uba_detour_init.
		u64 newPhdrCount       = u64(ePhnum) + 1;
		u64 newPhdrTableSize   = newPhdrCount * PhdrEntSize;

		u64 newFileOff         = AlignUp(image.size(), Page);
		u64 newVaddr           = AlignUp(maxVaddrEnd, Page);

		u64 blobFileOff        = newFileOff + newPhdrTableSize;
		u64 blobVaddr          = newVaddr   + newPhdrTableSize;

		u64 segFilesz          = newPhdrTableSize + blob.size();
		u64 segMemsz           = segFilesz;

		// --- Assemble output: original image | pad | new PHDRs | patched blob ----
		//
		// Done in place on a single Vector<u8> rather than three concatenations —
		// our minimal Vector doesn't have an iterator-range constructor and
		// resize() only zero-fills.
		u64 finalSize = newFileOff + newPhdrTableSize + blob.size();
		Vector<u8> out;
		out.resize(finalSize, 0);
		memcpy(out.data(), image.data(), image.size());
		// bytes between image.size() and newFileOff are already zeroed from resize()

		// Original PHDRs, then one new PT_LOAD entry describing the appended
		// region (covers both PHDR table and blob).
		u8* newPhdrs = out.data() + newFileOff;
		memcpy(newPhdrs, image.data() + ePhoff, u64(ePhnum) * PhdrEntSize);
		u8* newEntryPtr = newPhdrs + u64(ePhnum) * PhdrEntSize;
		WriteLE<u32>(newEntryPtr,  0, PtLoad);
		// RWX: the stub mixes code and writable state (globals) in one blob
		// so there's a single appended segment. Not ideal from a hardening
		// standpoint, but the target only needs to run inside UBA.
		WriteLE<u32>(newEntryPtr,  4, PfR | PfW | PfX);
		WriteLE<u64>(newEntryPtr,  8, newFileOff);
		WriteLE<u64>(newEntryPtr, 16, newVaddr);
		WriteLE<u64>(newEntryPtr, 24, newVaddr);
		WriteLE<u64>(newEntryPtr, 32, segFilesz);
		WriteLE<u64>(newEntryPtr, 40, segMemsz);
		WriteLE<u64>(newEntryPtr, 48, Page);

		// Blob: copy verbatim, then patch the sentinels.
		u8* blobOut = out.data() + blobFileOff;
		memcpy(blobOut, blob.data(), blob.size());

		// Sentinel 1: original e_entry (required — injection can't run without it).
		WriteLE<u64>(blobOut, sentinelOffset, eEntry);

		// Sentinel 2: internal/runtime/syscall.Syscall6 VA, if present.
		// Search for the 16-byte pair [Sentinel][Guard] at 8-byte alignment.
		// The pair pattern uniquely identifies the real g_syscall6 slot —
		// the sentinel alone can appear as a compile-time comparison
		// immediate in generated code. For non-Go targets or stripped
		// binaries the pair stays in place and the stub's runtime check
		// falls into "no hook target".
		u64 sys6Off = 0;
		bool sys6SentinelFound = false;
		u64 exitOff = 0;
		bool exitSentinelFound = false;
		for (u64 i = 0; i + 2 * sizeof(u64) <= blob.size(); i += sizeof(u64))
		{
			u64 a = 0, b = 0;
			ReadLE(blob.data(), i,                  a);
			ReadLE(blob.data(), i + sizeof(u64), b);
			if (!sys6SentinelFound && a == StubSyscall6Sentinel && b == StubSyscall6Guard)
			{
				sys6Off = i;
				sys6SentinelFound = true;
			}
			if (!exitSentinelFound && a == StubExitSentinel && b == StubExitGuard)
			{
				exitOff = i;
				exitSentinelFound = true;
			}
			if (sys6SentinelFound && exitSentinelFound)
				break;
		}
		u64 sys6Addr = FindSymbolValue(image.data(), image.size(), Syscall6SymbolName);
		if (sys6SentinelFound && sys6Addr != 0)
			WriteLE<u64>(blobOut, sys6Off, sys6Addr);

		u64 exitAddr = FindSymbolValue(image.data(), image.size(), ExitSymbolName);
		if (exitSentinelFound && exitAddr != 0)
			WriteLE<u64>(blobOut, exitOff, exitAddr);

		logger.Info(TC("  syscall6 VA         = 0x%llx (%s)"),
			(unsigned long long)sys6Addr,
			(sys6Addr != 0 ? TC("baked") : TC("not found — stub won't install Go hook")));
		logger.Info(TC("  runtime.exit VA     = 0x%llx (%s)"),
			(unsigned long long)exitAddr,
			(exitAddr != 0 ? TC("baked") : TC("not found — stub won't send Exit RPC")));

		u64 newEntry = blobVaddr + StubInitOffset;
		WriteLE<u64>(out.data(), OffEEntry,  newEntry);
		WriteLE<u64>(out.data(), OffEPhoff,  newFileOff);
		WriteLE<u16>(out.data(), OffEPhnum,  u16(newPhdrCount));

		logger.Info(TC("Patched static binary: %s -> %s"), inputPath, outputPath);
		logger.Info(TC("  original e_entry    = 0x%llx"), (unsigned long long)eEntry);
		logger.Info(TC("  new e_entry         = 0x%llx (stub)"), (unsigned long long)newEntry);
		logger.Info(TC("  new PT_LOAD vaddr   = 0x%llx (size 0x%llx)"), (unsigned long long)newVaddr, (unsigned long long)segMemsz);
		logger.Info(TC("  stub blob bytes     = %llu (sentinel at +%llu)"), (unsigned long long)blob.size(), (unsigned long long)sentinelOffset);

		if (!WriteAll(logger, outputPath, out.data(), out.size()))
			return logger.Error(TC("Failed to write output: %s"), outputPath);

		// Best-effort: mark the output executable on POSIX so it runs directly.
		#if !PLATFORM_WINDOWS
		chmod(outputPath, 0755);
		#endif

		return true;
	}
}

#endif
