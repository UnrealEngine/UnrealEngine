// Copyright Epic Games, Inc. All Rights Reserved.
// Links the web runtime modules that need no Engine module and checks each one a little. One
// line per check, then RUNTIMETEST PASS or RUNTIMETEST FAIL <name>. Runs in Node (the application check needs a page).

#include "CoreMinimal.h"
#include "RequiredProgramMainCPPInclude.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformInput.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/CommandLine.h"
#include "SocketSubsystem.h"
#include "ft2build.h"
#include FT_FREETYPE_H

#if PLATFORM_WASM
#include "WasmStartup.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogWasmRuntimeTest, Log, All);

IMPLEMENT_APPLICATION(WasmRuntimeTest, "WasmRuntimeTest");

namespace
{
	int32 GFailures = 0;
	FString GFirstFailure;

	void Report(const TCHAR* Name, bool bPassed, const FString& Detail)
	{
		const FString Line = FString::Printf(TEXT("RUNTIMETEST %s %s %s"), bPassed ? TEXT("check-pass") : TEXT("check-fail"), Name, *Detail);
		UE_LOGF(LogWasmRuntimeTest, Display, "%ls", *Line);
		FPlatformMisc::LocalPrint(*Line);
		if (!bPassed && GFailures++ == 0)
		{
			GFirstFailure = Name;
		}
	}

	bool IsNode()
	{
#if PLATFORM_WASM
		return FWasmStartup::IsNode();
#else
		return true;
#endif
	}

	// InputCore: the platform key maps name the DOM key codes the Wasm application reports (letters come from the char map)
	void CheckKeyMap()
	{
		uint32 Codes[256];
		FString Names[256];
		const uint32 Count = FPlatformInput::GetKeyMap(Codes, Names, UE_ARRAY_COUNT(Codes));
		FString NameOf13;
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			if (Codes[Index] == 13)
			{
				NameOf13 = Names[Index];
			}
		}
		const uint32 CharCount = FPlatformInput::GetCharKeyMap(Codes, Names, UE_ARRAY_COUNT(Codes));
		FString NameOfA;
		for (uint32 Index = 0; Index < CharCount; ++Index)
		{
			if (Codes[Index] == 'A')
			{
				NameOfA = Names[Index];
			}
		}
		Report(TEXT("keymap"), Count >= 50 && NameOf13 == TEXT("Enter") && NameOfA == TEXT("A"),
			FString::Printf(TEXT("keys=%u chars=%u code13=%s char65=%s"), Count, CharCount, *NameOf13, *NameOfA));
	}

	// Sockets: the browser's socket subsystem (SocketSubsystemWasm.cpp) carries datagrams over a WebSocket relay, so it reports a
	// network device; it answers address queries with loopback and creates no stream socket (the browser has none). No datagram
	// socket is made here: that needs the relay's WebSocket on the page
	void CheckSockets()
	{
		ISocketSubsystem* Subsystem = ISocketSubsystem::Get();
		FString HostName;
		const bool bPass = Subsystem != nullptr && Subsystem->HasNetworkDevice() && Subsystem->GetHostName(HostName)
			&& Subsystem->CreateSocket(NAME_Stream, TEXT("WasmRuntimeTest"), NAME_None) == nullptr
			&& Subsystem->GetLastErrorCode() == SE_EPROTONOSUPPORT;
		Report(TEXT("sockets"), bPass, FString::Printf(TEXT("platform-subsystem=%s host=%s"), Subsystem ? Subsystem->GetSocketAPIName() : TEXT("none"), *HostName));
	}

	// HTTP: the null implementation ([HTTP] bUseNullHttp=true) hands out requests that never touch a network
	void CheckHttp()
	{
		FHttpModule& Http = FModuleManager::LoadModuleChecked<FHttpModule>(TEXT("HTTP"));
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = Http.CreateRequest();
		Request->SetURL(TEXT("http://127.0.0.1:9/"));
		Report(TEXT("http"), Request->GetURL() == TEXT("http://127.0.0.1:9/"), TEXT("null request created"));
	}

	// ImageWrapper: a PNG round trip through libPNG and zlib
	void CheckPng()
	{
		IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		TSharedPtr<IImageWrapper> Writer = Module.CreateImageWrapper(EImageFormat::PNG);
		TArray<uint8> Pixels;
		for (int32 Index = 0; Index < 8 * 8; ++Index)
		{
			Pixels.Append({ uint8(Index * 4), uint8(255 - Index), uint8(Index * 7), 255 });
		}
		bool bPassed = Writer.IsValid() && Writer->SetRaw(Pixels.GetData(), Pixels.Num(), 8, 8, ERGBFormat::BGRA, 8);
		TArray64<uint8> Png = bPassed ? Writer->GetCompressed() : TArray64<uint8>();
		TArray64<uint8> Decoded;
		TSharedPtr<IImageWrapper> Reader = Module.CreateImageWrapper(EImageFormat::PNG);
		bPassed = bPassed && Png.Num() > 0 && Reader->SetCompressed(Png.GetData(), Png.Num()) && Reader->GetRaw(ERGBFormat::BGRA, 8, Decoded);
		bPassed = bPassed && Decoded.Num() == Pixels.Num() && FMemory::Memcmp(Decoded.GetData(), Pixels.GetData(), Pixels.Num()) == 0;
		Report(TEXT("png"), bPassed, FString::Printf(TEXT("png=%lld bytes"), Png.Num()));
	}

	// FreeType: the library initialises (SlateCore's font cache sits on it)
	void CheckFreeType()
	{
		FT_Library Library = nullptr;
		const FT_Error Error = FT_Init_FreeType(&Library);
		FT_Int Major = 0, Minor = 0, Patch = 0;
		if (Error == 0)
		{
			FT_Library_Version(Library, &Major, &Minor, &Patch);
			FT_Done_FreeType(Library);
		}
		Report(TEXT("freetype"), Error == 0, FString::Printf(TEXT("version=%d.%d.%d"), Major, Minor, Patch));
	}

	// ApplicationCore: the Wasm application (needs the page's canvas, so not in Node)
	void CheckApplication()
	{
		if (IsNode())
		{
			Report(TEXT("application"), true, TEXT("skipped in Node"));
			return;
		}
		TSharedPtr<GenericApplication> Application = MakeShareable(FPlatformApplicationMisc::CreateApplication());
		if (!Application.IsValid())
		{
			Report(TEXT("application"), false, TEXT("CreateApplication returned null"));
			return;
		}
		Application->PumpMessages(0.0f);
		Application->PollGameDeviceState(0.0f);
		Report(TEXT("application"), Application.IsValid(), FString::Printf(TEXT("gamepad=%d"), Application->IsGamepadAttached()));
	}
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
#if PLATFORM_WASM
	FWasmStartup::MountFileSystems("WasmRuntimeTest");
#endif
	FTaskTagScope Scope(ETaskTag::EGameThread);
	ON_SCOPE_EXIT
	{
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	if (int32 Ret = GEngineLoop.PreInit(ArgC, ArgV))
	{
		FPlatformMisc::LocalPrint(TEXT("RUNTIMETEST FAIL preinit"));
#if PLATFORM_WASM
		FWasmStartup::ExitProcess(Ret);
#else
		return Ret;
#endif
	}

	CheckKeyMap();
	CheckSockets();
	CheckHttp();
	CheckPng();
	CheckFreeType();
	CheckApplication();

	const FString Result = GFailures == 0 ? FString(TEXT("RUNTIMETEST PASS")) : FString::Printf(TEXT("RUNTIMETEST FAIL %s"), *GFirstFailure);
	UE_LOGF(LogWasmRuntimeTest, Display, "%ls", *Result);
	FPlatformMisc::LocalPrint(*Result);
	GLog->Flush();
#if PLATFORM_WASM
	FWasmStartup::ExitProcess(GFailures == 0 ? 0 : 1);
#else
	return GFailures == 0 ? 0 : 1;
#endif
}
