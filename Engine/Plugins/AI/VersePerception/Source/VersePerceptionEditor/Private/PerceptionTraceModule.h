// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TraceServices/ModuleService.h"

namespace UE::VersePerception::Editor
{
	/** Adds the perception analyzer and provider to every analysis session. */
	class FPerceptionTraceModule : public TraceServices::IModule
	{
	public:
		//~ Begin TraceServices::IModule Interface
		virtual void GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo) override;
		virtual void OnAnalysisBegin(TraceServices::IAnalysisSession& Session) override;
		virtual void GetLoggers(TArray<const TCHAR*>& OutLoggers) override;
		virtual const TCHAR* GetCommandLineArgument() override { return TEXT("verseperception"); }
		//~ End TraceServices::IModule Interface

	private:
		/** Name the module is listed under. */
		static const FName ModuleName;
	};
}
