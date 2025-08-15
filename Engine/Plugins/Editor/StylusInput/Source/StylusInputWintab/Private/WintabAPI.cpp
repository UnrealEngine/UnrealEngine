// Copyright Epic Games, Inc. All Rights Reserved.

#include "WintabAPI.h"

#include <StylusInputUtils.h>
#include <Windows/WindowsPlatformProcess.h>

#define LOG_PREAMBLE "WintabAPI"

using namespace UE::StylusInput::Private;

namespace UE::StylusInput::Wintab
{
	FWintabAPI::FWintabAPI()
	{
		auto GetDllHandle = [&DllHandles = DllHandles](const TCHAR* DllName) -> void* {
			void* DllHandle = FWindowsPlatformProcess::GetDllHandle(DllName);
			if (DllHandle)
			{
				DllHandles.Add(DllHandle);
				LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Retrieved DLL handle for {0}."), {DllName}));
			}
			else
			{
				LogError(LOG_PREAMBLE, FString::Format(TEXT("Could not get DLL handle for {0}."), {DllName}));
			}
			return DllHandle;
		};

		auto GetDllExport = []<typename FFuncType>(const TCHAR* DllName, void* DllHandle, const TCHAR* ExportName, FFuncType& ExportHandle)
		{
			void* FuncPtr = FWindowsPlatformProcess::GetDllExport(DllHandle, ExportName);
			if (FuncPtr)
			{
				LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Retrieved DLL export '{0}' from {1}."), {ExportName, DllName}));
			}
			else
			{
				LogError(LOG_PREAMBLE, FString::Format(TEXT("Could not get DLL export '{0}' in {1}."), {ExportName, DllName}));
			}
			ExportHandle = static_cast<FFuncType>(FuncPtr);
		};

		const TCHAR* User32DllName = TEXT("User32.dll");
		if (void* User32DllHandle = GetDllHandle(User32DllName))
		{
			GetDllExport(User32DllName, User32DllHandle, TEXT("GetWindowRect"), GetWindowRect);
			GetDllExport(User32DllName, User32DllHandle, TEXT("GetSystemMetrics"), GetSystemMetrics);
		}

		const TCHAR* Wintab32DllName = TEXT("Wintab32.dll");
		if (void* Wintab32DllHandle = GetDllHandle(Wintab32DllName))
		{
			GetDllExport(Wintab32DllName, Wintab32DllHandle, TEXT("WTInfoW"), WtInfo);
			GetDllExport(Wintab32DllName, Wintab32DllHandle, TEXT("WTOpenW"), WtOpen);
			GetDllExport(Wintab32DllName, Wintab32DllHandle, TEXT("WTClose"), WtClose);
			GetDllExport(Wintab32DllName, Wintab32DllHandle, TEXT("WTPacket"), WtPacket);
		}

		if (WtInfo)
		{
			bWintabIsAvailable = WtInfo(0, 0, nullptr) != 0;
			if (!bWintabIsAvailable)
			{
				LogVerbose(LOG_PREAMBLE, TEXT("Wintab Digitizer Services are not available."));
			}
			else
			{
				constexpr UINT OutputBufferSize = 1024;
				TCHAR OutputBuffer[OutputBufferSize];
				if (ensure(WtInfo(WTI_INTERFACE, IFC_WINTABID, OutputBuffer) <= OutputBufferSize * sizeof(TCHAR)))
				{
					InterfaceInfo.ID = OutputBuffer;

					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab ID: {0}"), {OutputBuffer}));
				}

				WORD SpecVersion;
				if (ensure(WtInfo(WTI_INTERFACE, IFC_SPECVERSION, &SpecVersion) == sizeof(SpecVersion)))
				{
					InterfaceInfo.SpecificationVersion = {static_cast<uint16>(SpecVersion >> 8), static_cast<uint16>(SpecVersion & 0xFF)};

					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Specification Version: {0}.{1}"),
					                                         {InterfaceInfo.SpecificationVersion.Major, InterfaceInfo.SpecificationVersion.Minor}));
				}

				WORD ImplVersion;
				if (ensure(WtInfo(WTI_INTERFACE, IFC_IMPLVERSION, &ImplVersion) == sizeof(ImplVersion)))
				{
					InterfaceInfo.ImplementationVersion = {static_cast<uint16>(ImplVersion >> 8), static_cast<uint16>(ImplVersion & 0xFF)};

					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Implementation Version: {0}.{1}"),
					                                         {InterfaceInfo.ImplementationVersion.Major, InterfaceInfo.ImplementationVersion.Minor}));
				}

				/*UINT NumDevices;
				if (ensure(WtInfo(WTI_INTERFACE, IFC_NDEVICES, &NumDevices) == sizeof(NumDevices)))
				{
					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Number of Connected Devices: {0}"), {NumDevices}));
				}*/

				UINT MaxNumCursorTypes;
				if (ensure(WtInfo(WTI_INTERFACE, IFC_NCURSORS, &MaxNumCursorTypes) == sizeof(MaxNumCursorTypes)))
				{
					InterfaceInfo.MaximumNumberOfCursorTypes = MaxNumCursorTypes;

					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Maximum Number of Cursor Types: {0}"), {MaxNumCursorTypes}));
				}

				UINT NumContexts;
				if (ensure(WtInfo(WTI_INTERFACE, IFC_NCONTEXTS, &NumContexts) == sizeof(NumContexts)))
				{
					InterfaceInfo.MaximumNumberOfContexts = NumContexts;

					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Maximum Number of Contexts: {0}"), {NumContexts}));
				}

				UINT ContextOptions;
				if (ensure(WtInfo(WTI_INTERFACE, IFC_CTXOPTIONS, &ContextOptions) == sizeof(ContextOptions)))
				{
					InterfaceInfo.bSupportsPacketMessages = ContextOptions & CXO_MESSAGES;
					InterfaceInfo.bSupportsCursorChangeMessages = ContextOptions & CXO_CSRMESSAGES;

					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Supports System Cursor Contexts: {0}"), {ContextOptions & CXO_SYSTEM ? TEXT("Yes") : TEXT("No")}));
					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Supports Pen Windows Contexts: {0}"), {ContextOptions & CXO_PEN ? TEXT("Yes") : TEXT("No")}));
					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Supports WT_PACKET Messages: {0}"), {ContextOptions & CXO_MESSAGES ? TEXT("Yes") : TEXT("No")}));
					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Supports WT_CSRCHANGE  Messages: {0}"), {ContextOptions & CXO_CSRMESSAGES ? TEXT("Yes") : TEXT("No")}));
					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Supports Margins: {0}"), {ContextOptions & CXO_MARGIN ? TEXT("Yes") : TEXT("No")}));
					LogVerbose(LOG_PREAMBLE, FString::Format(TEXT("Wintab Supports Inside Margins: {0}"), {ContextOptions & CXO_MGNINSIDE ? TEXT("Yes") : TEXT("No")}));
				}
			}
		}
	}

	FWintabAPI::~FWintabAPI()
	{
		for (void* DllHandle : DllHandles)
		{
			FWindowsPlatformProcess::FreeDllHandle(DllHandle);
		}
	}

	bool FWintabAPI::DriverIsAvailable()
	{
		if (void* Wintab32DllHandle = FWindowsPlatformProcess::GetDllHandle(TEXT("Wintab32.dll")))
		{
			if (FFuncWtInfo* WtInfo = static_cast<FFuncWtInfo*>(FWindowsPlatformProcess::GetDllExport(Wintab32DllHandle, TEXT("WTInfoW"))))
			{
				if (WtInfo(0, 0, nullptr) != 0)
				{
					return true;
				}
			}
		}

		return false;
	}

	FName FWintabAPI::GetName()
	{
		static FName Name("Wintab");
		return Name;
	}

	const FWintabAPI& FWintabAPI::GetInstance()
	{
		static FWintabAPI WintabAPI;
		return WintabAPI;
	}

	bool FWintabAPI::SatisfiesRequirements() const
	{
		bool bSuccess = true;

		bSuccess &= bWintabIsAvailable;
		bSuccess &= GetWindowRect != nullptr;
		bSuccess &= GetSystemMetrics != nullptr;
		bSuccess &= WtInfo != nullptr;
		bSuccess &= WtOpen != nullptr;
		bSuccess &= WtClose != nullptr;
		bSuccess &= WtPacket != nullptr;

		return bSuccess;
	}
}

#undef LOG_PREAMBLE
