// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicSlateStyle.h"
#include "Modules/ModuleManager.h"


namespace UE::Subsonic::Editor
{
	class FModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			StyleSet = MakeShared<FSlateStyle>();
		}

		virtual void ShutdownModule() override
		{
			StyleSet.Reset();
		}

		TSharedPtr<FSlateStyleSet> StyleSet;
	};
} // namespace UE::Subsonic::Editor


IMPLEMENT_MODULE(UE::Subsonic::Editor::FModule, SubsonicEditor);
