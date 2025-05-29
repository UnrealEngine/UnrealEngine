// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <HAL/Platform.h>

#if PLATFORM_WINDOWS && STYLUSINPUT_USE_WINTAB

#include <Containers/Array.h>
#include <Containers/UnrealString.h>
#include <Templates/UniquePtr.h>
#include <Windows/WindowsPlatformProcess.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <WINTAB.H>
#define PACKETDATA (/*PK_CONTEXT |*/ PK_STATUS | PK_TIME | /*PK_CHANGED |*/ PK_SERIAL_NUMBER | PK_CURSOR | PK_BUTTONS | PK_X | PK_Y | PK_Z | PK_NORMAL_PRESSURE | PK_TANGENT_PRESSURE | PK_ORIENTATION | PK_ROTATION)
#define PACKETMODE PK_BUTTONS
#include <PKTDEF.H>
#undef INT // WINTAB.H defines an INT macro that collides with a macro definition in AllowWindowsPlatformTypes.h when using Unity builds.

#define WTINFO_WORKAROUND_FOR_OUTPUT_BUFFER_SIZE_BUG 0

namespace UE::StylusInput::Private::Wintab
{
	struct FWintabInterfaceInfo
	{
		struct FVersion
		{
			uint16 Major;
			uint16 Minor;
		};

		FString ID;
		FVersion SpecificationVersion = { 0, 0 };
		FVersion ImplementationVersion = { 0, 0 };
		uint32 MaximumNumberOfCursorTypes = 0;
		uint32 MaximumNumberOfContexts = 0;
		bool bSupportsPacketMessages = false;
		bool bSupportsCursorChangeMessages = false;
	};

	class FWintabAPI
	{
	public:
		static const FWintabAPI& GetInstance();

		bool SatisfiesRequirements() const;

		using FFuncGetWindowRect = BOOL(HWND, LPRECT);
		FFuncGetWindowRect* GetWindowRect = nullptr;

		using FFuncGetSystemMetrics = int(int);
		FFuncGetSystemMetrics* GetSystemMetrics = nullptr;

		using FFuncWtInfo = UINT(UINT, UINT, LPVOID);
		FFuncWtInfo* WtInfo = nullptr;

		using FFuncWtOpen = HCTX(HWND, LPLOGCONTEXT, BOOL);
		FFuncWtOpen* WtOpen = nullptr;

		using FFuncWtClose = BOOL(HCTX);
		FFuncWtClose* WtClose = nullptr;

		using FFuncWtPacket = BOOL(HCTX, UINT, LPVOID);
		FFuncWtPacket* WtPacket = nullptr;

		FWintabInterfaceInfo InterfaceInfo;

	private:

		FWintabAPI();
		~FWintabAPI();

		TArray<void*> DllHandles;

		bool bWintabIsAvailable = false;
	};

	inline uint32 HctxToUint32(const HCTX Hctx)
	{
		return IntCastChecked<uint32>(reinterpret_cast<uint64>(Hctx));
	}

	inline float Fix32ToFloat(const FIX32 Value)
	{
		return static_cast<float>(HIWORD(Value)) + LOWORD(Value) / 65536.0f;
	}

#if WTINFO_WORKAROUND_FOR_OUTPUT_BUFFER_SIZE_BUG

	/*
	 * Apparently, some drivers have issues with a nullptr being passed as output buffer for WtInfo() calls.
	 * The workaround is to just always have a fixed size buffer and hope for the best.
	 */

	class FWintabInfoOutputBuffer
	{
	public:
		void Allocate(const UINT Category, const UINT Index)
		{
			if (!Buffer.IsValid())
			{
				Buffer.Reset(new TCHAR[Size]);
			}
			Buffer[0] = 0;
		}

		TCHAR* Get() const { return Buffer.Get(); }
		constexpr UINT SizeInBytes() { return Size * sizeof(TCHAR); }

	private:
		enum { Size = 1024 };
		TUniquePtr<TCHAR[]> Buffer;
	};

#else

	class FWintabInfoOutputBuffer
	{
	public:
		FWintabInfoOutputBuffer()
			: WintabAPI(FWintabAPI::GetInstance())
		{
		}

		void Allocate(const UINT Category, const UINT Index)
		{
			// If the following call crashes, consider enabling the workaround available via WTINFO_WORKAROUND_FOR_OUTPUT_BUFFER_SIZE_BUG.
			const UINT RequiredSize = WintabAPI.WtInfo(Category, Index, nullptr)  / sizeof(TCHAR);

			if (Size < RequiredSize)
			{
				Size = RequiredSize;
				Buffer.Reset(new TCHAR[Size]);
			}
			if (Size > 0)
			{
				Buffer[0] = 0;
			}
		}

		TCHAR* Get() const { return Buffer.Get(); }
		UINT SizeInBytes() const { return Size * sizeof(TCHAR); }

	private:
		const FWintabAPI& WintabAPI;
		TUniquePtr<TCHAR[]> Buffer;
		UINT Size = 0;
	};

#endif
}

/*
 * TODO 
 * [ ] RealTimeStylus replace TimerTick value at earliest opportunity
 * [ ] DPI scaling?
 * [ ] Handle removing/adding tablet while running (evaluate WT_INFOCHANGE event)
 * [ ] PK_BUTTONS (plus RealtimeStylus buttons)
 * [ ] Queue size
 * [ ] Query multiple packets at once
 * [ ] Async
 * [ ] Deal with cursors not having a physical ID
 * [ ] Make available by default (with additional editor settings)
 * [ ] Propagate buttons data for both Wintab and Windows (StylusButtonDown/StylusButtonDown events)
 * [ ] Allegedly, some Wintab libraries don't handle relative button presses, so maybe switch to absolute?
 * [ ] Lost packet stats?
 * [ ] RealTimeStylus StylusInRange and StylusOutOfRange events (re-evaluate stylus info?)
 */

#endif
