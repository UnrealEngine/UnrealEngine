// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "ContentBrowserConfig.h"
#include "ContentSources/Widgets/SContentSourcesView.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

BEGIN_DEFINE_SPEC(FContentSourcesViewSpec, "Editor.ContentBrowser.ContentSourcesView", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FContentSourcesViewSpec)

void FContentSourcesViewSpec::Define()
{
	using namespace UE::Editor::ContentBrowser;

	It("saves whether the source bar shows its labels for its Content Browser", [this]()
	{
		// The first Content Browser makes and loads the config, which a test can run before. The test saves the config, so it loads it
		if (!UContentBrowserConfig::Get())
		{
			UContentBrowserConfig::Initialize();
			if (UContentBrowserConfig* NewConfig = UContentBrowserConfig::Get())
			{
				NewConfig->LoadEditorConfig();
			}
		}
		UContentBrowserConfig* Config = UContentBrowserConfig::Get();
		if (!TestNotNull(TEXT("The Content Browser config"), Config))
		{
			return;
		}
		const FName ContentBrowserName(*FString::Printf(TEXT("ContentSourcesViewTest%s"), *FGuid::NewGuid().ToString()));
		{
			const TSharedRef<SContentSourcesView> View = SNew(SContentSourcesView).ContentBrowserName(ContentBrowserName);
			TestTrue("The source bar shows its labels by default", View->AreSourceBarLabelsShown());
			View->SetSourceBarLabelsShown(false);
			TestFalse("The source bar hides its labels", View->AreSourceBarLabelsShown());
		}
		const TSharedRef<SContentSourcesView> NextView = SNew(SContentSourcesView).ContentBrowserName(ContentBrowserName);
		TestFalse("The next view of the same Content Browser hides its labels", NextView->AreSourceBarLabelsShown());
		const FName OtherContentBrowserName(*FString::Printf(TEXT("ContentSourcesViewTest%s"), *FGuid::NewGuid().ToString()));
		const TSharedRef<SContentSourcesView> OtherView = SNew(SContentSourcesView).ContentBrowserName(OtherContentBrowserName);
		TestTrue("Another Content Browser keeps its labels", OtherView->AreSourceBarLabelsShown());
		// The view saved the config with the instance of the test
		Config->Instances.Remove(ContentBrowserName);
		Config->SaveEditorConfig();
	});
}

#endif // WITH_TESTS
