// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISolarisIde.h"
#include "SVplHost.h"
#include "uLangVplModule.h"
#include "uLang/SourceProject/SourceFileProject.h"
#include "ULangUEUtils.h"

class FVersaTilesDocument
{
public:
	FVersaTilesDocument() {}
	TSharedRef<IVplHost> InitVplWidget(const uLang::CUTF8String& InPath, const uLang::CUTF8String& Dir)
	{
		TSharedPtr<ISolarisIde> DevEnv = IULangVplModule::Get().GetDevEnv();
		Path = InPath;
		LocalDataSource = DevEnv->AddDataSource(Path);
		
		TSharedRef<IVplHost> VplHostRef = DevEnv->MakeVplFromDataSource(LocalDataSource.ToSharedRef());
		VplHost = VplHostRef;
		return VplHostRef;
	}
	TSharedRef<IVplHost> InitVplWidget(uLang::TSRef<uLang::ISourceSnippet> InLocalDataSource)
	{
		TSharedPtr<ISolarisIde> DevEnv = IULangVplModule::Get().GetDevEnv();
		Path = InLocalDataSource->GetPath();
		LocalDataSource = DevEnv->AddDataSource(InLocalDataSource);
		
		TSharedRef<IVplHost> VplHostRef = DevEnv->MakeVplFromDataSource(LocalDataSource.ToSharedRef());
		VplHost = VplHostRef;
		return VplHostRef;
	}

	TSharedPtr<ISolIdeDataSource> GetDataSource() { return LocalDataSource; }

	TSharedPtr<IVplHost> GetVplHost() { return VplHost; }
	TSharedPtr<SDockTab> GetDocumentTab() { return DocumentTab; }
	void SetDocumentTab(TSharedPtr<SDockTab> InDocumentTab) { DocumentTab = InDocumentTab; }

private: 
	TSharedPtr<ISolIdeDataSource> DataSource;
	TSharedPtr<ISolarisIde> SolIdeRef;
	TSharedPtr<IVplHost> VplHost;

	uLang::CUTF8String Path;
	TSharedPtr<SDockTab> DocumentTab;

	uLang::CUTF8String ProgramText;
	TSharedPtr<ISolIdeDataSource> LocalDataSource;
};
