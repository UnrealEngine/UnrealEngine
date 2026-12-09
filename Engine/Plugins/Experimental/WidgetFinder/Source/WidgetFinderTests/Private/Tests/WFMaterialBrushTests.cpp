// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetCompilingManager.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CQTest.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameters.h"
#include "Shared/WFTestScope.h"
#include "Styling/SlateBrush.h"
#include "Types/ISlateMetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "WFSubsystem.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::WidgetFinderTests::MaterialBrush
{
	inline const TCHAR* MaterialWindowTitle = TEXT("WidgetFinderMaterialTestWindow");

	/** The text carries brackets, to search for them escaped. */
	inline const TCHAR* BracketLabelText = TEXT("[WF] Material");

	/** Starts and ends with a bracket without being wrapped in one pair. */
	inline const TCHAR* TwoBracketsText = TEXT("[WF] Draft [v2]");

	/** Ends with a space, which an argument keeps only when it is escaped. */
	inline const TCHAR* TrailingSpaceText = TEXT("WF Trailing ");

	/** A parameter name holding both characters the stored Parameter=Texture elements are split at. */
	inline const TCHAR* OddParameterName = TEXT("UI | Icon=Alt");

	namespace Tags
	{
		inline const FName Dynamic(TEXT("WFMatDynamic"));
		inline const FName Base(TEXT("WFMatBase"));
		inline const FName Texture(TEXT("WFMatTexture"));
		inline const FName Layered(TEXT("WFMatLayered"));
		inline const FName Label(TEXT("WFMatLabel"));
		inline const FName Odd(TEXT("WFMatOdd"));
		inline const FName Partial(TEXT("WFMatPartial"));
	}

	static TSharedRef<SWidget> Tagged(TSharedRef<SWidget> Widget, FName Tag)
	{
		Widget->AddMetadata(MakeShared<FTagMetaData>(Tag));
		return Widget;
	}

	static FSlateBrush MakeBrush(UObject* Resource)
	{
		FSlateBrush Brush;
		Brush.SetResourceObject(Resource);
		Brush.ImageSize = FVector2f(32.f, 32.f);
		return Brush;
	}

	/**
	 * Icons as Fortnite's UI draws them: one material whose Icon texture parameter a dynamic instance sets
	 * per widget. The chain is dynamic instance > MI asset > material, each level setting another texture,
	 * so a test reads which level won.
	 */
	TEST_CLASS_WITH_FLAGS(WidgetFinderMaterialBrush, "Editor.WidgetFinder.MaterialBrush", WidgetFinderTestFlags)
	{
		FTestScope Scope;
		TSharedPtr<SWindow> Window;

		FString MaterialName;
		FString InstanceName;
		TStrongObjectPtr<UTexture2D> DefaultTexture;
		TStrongObjectPtr<UTexture2D> WhiteTexture;
		TStrongObjectPtr<UTexture2D> BlackTexture;
		TStrongObjectPtr<UMaterial> Material;
		TStrongObjectPtr<UMaterialInstanceConstant> Instance;
		TStrongObjectPtr<UMaterialInstanceDynamic> Dynamic;
		TStrongObjectPtr<UMaterialInstanceDynamic> LayerDynamic;
		TStrongObjectPtr<UMaterial> OddMaterial;
		TStrongObjectPtr<UMaterial> PartialMaterial;

		/** Outlive the window, the images holding them by pointer. */
		FSlateBrush DynamicBrush;
		FSlateBrush BaseBrush;
		FSlateBrush TextureBrush;
		FSlateBrush LayerBrush;
		FSlateBrush OddBrush;
		FSlateBrush PartialBrush;

		BEFORE_EACH()
		{
			Scope.Setup();

			DefaultTexture.Reset(LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture")));
			WhiteTexture.Reset(LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture")));
			BlackTexture.Reset(LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/Black.Black")));
			ASSERT_THAT(IsTrue(DefaultTexture.IsValid() && WhiteTexture.IsValid() && BlackTexture.IsValid(), TEXT("The engine textures load")));

			// In packages, so both count as assets: only the dynamic instances are transient.
			static int32 NextAssetIndex = 0;
			const int32 AssetIndex = NextAssetIndex++;
			MaterialName = FString::Printf(TEXT("M_WFTestIcon_%d"), AssetIndex);
			InstanceName = FString::Printf(TEXT("MI_WFTestIcon_%d"), AssetIndex);

			Material.Reset(NewObject<UMaterial>(CreatePackage(*FString::Printf(TEXT("/Temp/WidgetFinderTests/%s"), *MaterialName)),
				FName(*MaterialName), RF_Public));
			Material->MaterialDomain = MD_UI;
			UMaterialExpressionTextureSampleParameter2D* Icon = NewObject<UMaterialExpressionTextureSampleParameter2D>(Material.Get());
			Icon->ParameterName = TEXT("Icon");
			Icon->Texture = DefaultTexture.Get();
			Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Icon);
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Icon);
			Material->PostEditChange();

			Instance.Reset(NewObject<UMaterialInstanceConstant>(CreatePackage(*FString::Printf(TEXT("/Temp/WidgetFinderTests/%s"), *InstanceName)),
				FName(*InstanceName), RF_Public));
			Instance->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Material.Get());
			Instance->PostEditChange();

			const FString OddName = FString::Printf(TEXT("M_WFTestOdd_%d"), AssetIndex);
			OddMaterial.Reset(NewObject<UMaterial>(CreatePackage(*FString::Printf(TEXT("/Temp/WidgetFinderTests/%s"), *OddName)),
				FName(*OddName), RF_Public));
			OddMaterial->MaterialDomain = MD_UI;
			UMaterialExpressionTextureSampleParameter2D* OddIcon = NewObject<UMaterialExpressionTextureSampleParameter2D>(OddMaterial.Get());
			OddIcon->ParameterName = OddParameterName;
			OddIcon->Texture = BlackTexture.Get();
			OddMaterial->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(OddIcon);
			OddMaterial->GetEditorOnlyData()->EmissiveColor.Connect(0, OddIcon);
			OddMaterial->PostEditChange();

			// One parameter wired to the output and one wired to nothing, which the compiled material does not sample.
			const FString PartialName = FString::Printf(TEXT("M_WFTestPartial_%d"), AssetIndex);
			PartialMaterial.Reset(NewObject<UMaterial>(CreatePackage(*FString::Printf(TEXT("/Temp/WidgetFinderTests/%s"), *PartialName)),
				FName(*PartialName), RF_Public));
			PartialMaterial->MaterialDomain = MD_UI;
			UMaterialExpressionTextureSampleParameter2D* Shown = NewObject<UMaterialExpressionTextureSampleParameter2D>(PartialMaterial.Get());
			Shown->ParameterName = TEXT("Shown");
			Shown->Texture = DefaultTexture.Get();
			PartialMaterial->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Shown);
			PartialMaterial->GetEditorOnlyData()->EmissiveColor.Connect(0, Shown);
			UMaterialExpressionTextureSampleParameter2D* Unwired = NewObject<UMaterialExpressionTextureSampleParameter2D>(PartialMaterial.Get());
			Unwired->ParameterName = TEXT("Unwired");
			Unwired->Texture = BlackTexture.Get();
			PartialMaterial->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Unwired);
			PartialMaterial->PostEditChange();

			// Compiled before the window shows them, so what each material samples is known when its widget is read.
			FAssetCompilingManager::Get().FinishAllCompilation();

			Dynamic.Reset(UMaterialInstanceDynamic::Create(Instance.Get(), GetTransientPackage()));
			Dynamic->SetTextureParameterValue(TEXT("Icon"), WhiteTexture.Get());
			LayerDynamic.Reset(UMaterialInstanceDynamic::Create(Instance.Get(), GetTransientPackage()));
			LayerDynamic->SetTextureParameterValue(TEXT("Icon"), BlackTexture.Get());

			DynamicBrush = MakeBrush(Dynamic.Get());
			BaseBrush = MakeBrush(Material.Get());
			TextureBrush = MakeBrush(DefaultTexture.Get());
			LayerBrush = MakeBrush(LayerDynamic.Get());
			OddBrush = MakeBrush(OddMaterial.Get());
			PartialBrush = MakeBrush(PartialMaterial.Get());

			const TSharedRef<SLayeredImage> Layered = SNew(SLayeredImage).Image(&TextureBrush);
			Layered->AddLayer(&LayerBrush);

			Window = SNew(SWindow)
				.Title(FText::FromString(MaterialWindowTitle))
				.ClientSize(FVector2f(200.f, 300.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[ Tagged(SNew(SImage).Image(&DynamicBrush), Tags::Dynamic) ]
					+ SVerticalBox::Slot().AutoHeight()[ Tagged(SNew(SImage).Image(&BaseBrush), Tags::Base) ]
					+ SVerticalBox::Slot().AutoHeight()[ Tagged(SNew(SImage).Image(&TextureBrush), Tags::Texture) ]
					+ SVerticalBox::Slot().AutoHeight()[ Tagged(Layered, Tags::Layered) ]
					+ SVerticalBox::Slot().AutoHeight()[ Tagged(SNew(SImage).Image(&OddBrush), Tags::Odd) ]
					+ SVerticalBox::Slot().AutoHeight()[ Tagged(SNew(SImage).Image(&PartialBrush), Tags::Partial) ]
					+ SVerticalBox::Slot().AutoHeight()[ Tagged(SNew(STextBlock).Text(FText::FromString(BracketLabelText)), Tags::Label) ]
					+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(FText::FromString(TwoBracketsText)) ]
					+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(FText::FromString(TrailingSpaceText)) ]
				];
			FSlateApplication::Get().AddWindow(Window.ToSharedRef());
			TickSlate();
		}

		AFTER_EACH()
		{
			if (Window.IsValid())
			{
				Window->RequestDestroyWindow();
				Window.Reset();
			}
			Scope.TearDown();
		}

		static FString InWindow(const TCHAR* Inner)
		{
			return FString::Printf(TEXT("and(windowtitle(%s), %s)"), MaterialWindowTitle, Inner);
		}

		static int32 Count(const TCHAR* Inner)
		{
			return RunQuery(InWindow(Inner)).TotalMatchCount;
		}

		static bool IsWindowStored()
		{
			TickSlate();
			return Count(TEXT("tag(WFMat*)")) == 7;
		}

		/** The tagged widget's returned fields, or an empty match when it is not stored. */
		static FWidgetFinderQueryMatch FieldsOf(FName Tag, TArray<FName> Fields)
		{
			const FWidgetFinderQueryResponse Response = RunQueryWithFields(InWindow(*FString::Printf(TEXT("tag(%s)"), *Tag.ToString())),
				MoveTemp(Fields));
			return Response.Results.IsEmpty() ? FWidgetFinderQueryMatch() : Response.Results[0];
		}

		TEST_METHOD(DynamicInstance_ReportsTheAssetAndTheTextureItSet)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					const FWidgetFinderQueryMatch Match = FieldsOf(Tags::Dynamic,
						{ FName("brushname"), FName("brushmatassetname"), FName("brushmatassetpath"),
						  FName("brushmattexname"), FName("brushmattexpath") });

					ASSERT_THAT(AreEqual(Dynamic->GetName(), FieldString(Match, TEXT("brushname")), TEXT("brushname stays the dynamic instance")));
					ASSERT_THAT(AreEqual(InstanceName, FieldString(Match, TEXT("brushmatassetname")),
						TEXT("The first asset behind the dynamic instance")));
					ASSERT_THAT(AreEqual(FString::Printf(TEXT("/Temp/WidgetFinderTests/%s.%s"), *InstanceName, *InstanceName), FieldString(Match,
						TEXT("brushmatassetpath"))));
					ASSERT_THAT(AreEqual(FString(TEXT("Icon=WhiteSquareTexture")), FieldString(Match, TEXT("brushmattexname")),
						TEXT("The texture the dynamic instance set, not the material's default")));
					ASSERT_THAT(AreEqual(FString(TEXT("Icon=/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture")), FieldString(Match,
						TEXT("brushmattexpath"))));
				});
		}

		TEST_METHOD(BaseMaterial_ReportsItsDefaultTexture)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					const FWidgetFinderQueryMatch Match = FieldsOf(Tags::Base, { FName("brushmatassetname"), FName("brushmattexname") });
					ASSERT_THAT(AreEqual(MaterialName, FieldString(Match, TEXT("brushmatassetname")), TEXT("A material asset is its own asset")));
					ASSERT_THAT(AreEqual(FString(TEXT("Icon=DefaultTexture")), FieldString(Match, TEXT("brushmattexname")),
						TEXT("No instance overrides it, so the material's default")));
				});
		}

		TEST_METHOD(TextureBrush_HasNoMaterialFields)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					const FWidgetFinderQueryMatch Match = FieldsOf(Tags::Texture,
						{ FName("brushname"), FName("brushmatassetname"), FName("brushmattexname") });
					ASSERT_THAT(AreEqual(FString(TEXT("DefaultTexture")), FieldString(Match, TEXT("brushname")),
						TEXT("brushname already is the texture")));
					ASSERT_THAT(IsNull(FindField(Match, TEXT("brushmatassetname"))));
					ASSERT_THAT(IsNull(FindField(Match, TEXT("brushmattexname"))));
					ASSERT_THAT(AreEqual(0, Count(TEXT("and(tag(WFMatTexture), brushmattexname(*))"))));
				});
		}

		TEST_METHOD(Term_MatchesTheTextureThenTheParameterThenTheLayer)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname(WhiteSquareTexture)")), TEXT("The texture alone")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname(*Square*)")), TEXT("The texture globs")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname(*Square*, Icon)")), TEXT("Held by that parameter")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("brushmattexname(*Square*, Mask)")), TEXT("Not by another")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname(*Square*, Icon, 0)")), TEXT("On the widget's own image")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("brushmattexname(*Square*, Icon, 1)")), TEXT("Not on an overlay")));

					ASSERT_THAT(AreEqual(0, Count(TEXT("brushmattexname(Icon)")), TEXT("The first argument is the texture, never the parameter")));
					ASSERT_THAT(AreEqual(3, Count(TEXT("brushmattexname(*, Icon)")), TEXT("Every material brush with an Icon parameter")));

					ASSERT_THAT(AreEqual(1, Count(TEXT("and(tag(WFMatLayered), brushmattexname(Black, *, 1))")),
						TEXT("The overlay's texture, on layer 1")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("and(tag(WFMatLayered), brushmattexname(Black, *, 0))")),
						TEXT("The base image is a texture")));

					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexpath(/Engine/EngineResources/WhiteSquareTexture*)"))));
					ASSERT_THAT(AreEqual(2, Count(*FString::Printf(TEXT("brushmatassetname(%s)"), *InstanceName)),
						TEXT("Both dynamic instances share the asset, one of them drawing a layer")));
					ASSERT_THAT(AreEqual(1, Count(*FString::Printf(TEXT("brushmatassetname(%s, 1)"), *InstanceName)), TEXT("The layer's")));

					ASSERT_THAT(AreEqual(1, Count(TEXT("any(WhiteSquareTexture)")), TEXT("any() reaches the texture with no parameter named")));
				});
		}

		/** Setting a texture on a dynamic instance invalidates no widget, so only the store's own compare sees it. */
		TEST_METHOD(SetTexture_OnTheDynamicInstance_ReachesTheStore)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(1, Count(TEXT("and(tag(WFMatDynamic), brushmattexname(WhiteSquareTexture))"))));
					Dynamic->SetTextureParameterValue(TEXT("Icon"), BlackTexture.Get());
				})
				.Until([]()
				{
					TickSlate();
					return Count(TEXT("and(tag(WFMatDynamic), brushmattexname(Black))")) == 1;
				}, FTimespan::FromSeconds(10.0))
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(0, Count(TEXT("and(tag(WFMatDynamic), brushmattexname(WhiteSquareTexture))")),
						TEXT("The old texture is gone from the row")));
				});
		}

		/** A parameter's name is free text, so the characters the stored elements are split at are escaped in it. */
		TEST_METHOD(ParameterName_HoldingTheSeparators_StaysOneKey)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					const FWidgetFinderQueryMatch Match = FieldsOf(Tags::Odd, { FName("brushmattexname") });
					ASSERT_THAT(AreEqual(FString(TEXT("UI \\| Icon\\=Alt=Black")), FieldString(Match, TEXT("brushmattexname")),
						TEXT("The field returns the name with its separators escaped")));

					ASSERT_THAT(AreEqual(1, Count(TEXT("and(tag(WFMatOdd), brushmattexname(Black))")), TEXT("The texture is the whole value")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("and(tag(WFMatOdd), brushmattexname(Black, UI \\| Icon=Alt))")),
						TEXT("And the parameter the whole key")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("and(tag(WFMatOdd), brushmattexname(*, UI*Alt))"))));
					ASSERT_THAT(AreEqual(0, Count(TEXT("and(tag(WFMatOdd), brushmattexname(*, Icon))")),
						TEXT("No key starts after the name's own separator")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("and(tag(WFMatOdd), brushmattexname(Alt*))")),
						TEXT("Nor does the value start after the name's own =")));
				});
		}

		/** A parameter the compiled material does not sample, here one wired to nothing, is declared but not drawn. */
		TEST_METHOD(ParameterTheMaterialDoesNotSample_IsNotListed)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					TArray<UTexture*> Sampled;
					PartialMaterial->GetUsedTextures(Sampled);
					if (Sampled.IsEmpty())
					{
						TestRunner->AddInfo(TEXT("Skipped: the material has no compiled shader here, and every parameter is then listed."));
						return;
					}
					ASSERT_THAT(IsTrue(Sampled.Contains(DefaultTexture.Get()) && !Sampled.Contains(BlackTexture.Get()),
						TEXT("The engine reports the wired parameter's texture alone")));

					const FWidgetFinderQueryMatch Match = FieldsOf(Tags::Partial, { FName("brushmattexname") });
					ASSERT_THAT(AreEqual(FString(TEXT("Shown=DefaultTexture")), FieldString(Match, TEXT("brushmattexname")),
						TEXT("Only the sampled parameter is listed")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("and(tag(WFMatPartial), brushmattexname(Black))")),
						TEXT("The other one's texture finds nothing")));
				});
		}

		TEST_METHOD(CaseBrackets_ApplyToTheArgumentTheyWrap)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname(whitesquaretexture)")), TEXT("Case-insensitive by default")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("brushmattexname([whitesquaretexture])")), TEXT("Wrapped, the texture is case-sensitive")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname([WhiteSquareTexture])"))));
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname([*Square*], icon)")), TEXT("The other argument keeps ignoring case")));

					ASSERT_THAT(AreEqual(0, Count(TEXT("brushmattexname(whitesquaretexture, [icon])")),
						TEXT("Wrapped, the parameter is case-sensitive")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("brushmattexname(whitesquaretexture, [Icon])")),
						TEXT("While the texture keeps ignoring case")));

					const FWidgetFinderQueryResponse BracketTerm = RunQuery(InWindow(TEXT("brushmattexname[WhiteSquareTexture]")));
					ASSERT_THAT(IsFalse(BracketTerm.bSuccess, TEXT("Brackets wrap an argument, never a term")));
					ASSERT_THAT(IsTrue(BracketTerm.ErrorMessage.ToString().Contains(TEXT("brushmattexname([value])")),
						TEXT("The error says what to write instead")));

					ASSERT_THAT(IsTrue(RunQuery(TEXT("[WhiteSquareTexture]")).TotalMatchCount >= 1,
						TEXT("Free text wrapped in brackets is a case-sensitive any()")));
					ASSERT_THAT(AreEqual(0, RunQuery(TEXT("[whitesquaretexture]")).TotalMatchCount));

					ASSERT_THAT(AreEqual(1, Count(TEXT("sel(//tag([WFMatLabel]))")), TEXT("In a selector path too")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("sel(//tag([wfmatlabel]))"))));

					const FWidgetFinderQueryResponse BracketedLayer = RunQuery(InWindow(TEXT("brushmattexname(*, *, [0])")));
					ASSERT_THAT(IsFalse(BracketedLayer.bSuccess, TEXT("Case brackets on a number are an error")));
					ASSERT_THAT(IsFalse(BracketedLayer.ErrorMessage.IsEmpty()));
				});
		}

		TEST_METHOD(EscapedBrackets_AreText)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsWindowStored(); })
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(1, Count(TEXT("text(\\[WF\\] Material)")), TEXT("Escaped brackets are the characters")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("text(\\[wf\\] material)")), TEXT("And ignore case like any text")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("text([\\[WF\\] Material])")), TEXT("Wrapped as well, for a case-sensitive match")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("text([\\[wf\\] material])"))));
					ASSERT_THAT(AreEqual(1, Count(TEXT("text([WF] Material)")), TEXT("Brackets not wrapping the whole argument stay text")));

					ASSERT_THAT(AreEqual(1, Count(TEXT("text([wf] draft [v2])")), TEXT("Two bracketed words are text, not one wrapped argument")));
					ASSERT_THAT(IsTrue(RunQuery(TEXT("[wf] draft [v2]")).TotalMatchCount >= 1, TEXT("As free text too")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("text([\\[WF\\] Draft \\[v2\\]])")), TEXT("Wrapped once its own brackets are escaped")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("text([\\[wf\\] draft \\[v2\\]])"))));

					ASSERT_THAT(AreEqual(1, Count(TEXT("text(WF Trailing\\ )")), TEXT("An escaped trailing space is part of the argument")));
					ASSERT_THAT(AreEqual(1, Count(TEXT("text([WF Trailing\\ ])")), TEXT("Inside case brackets too")));
					ASSERT_THAT(AreEqual(0, Count(TEXT("text(WF Trailing )")), TEXT("Unescaped, it is trimmed")));
					ASSERT_THAT(IsTrue(RunQuery(TEXT("WF Trailing\\ ")).TotalMatchCount >= 1, TEXT("Free text keeps the escaped space too")));
					ASSERT_THAT(AreEqual(0, RunQuery(TEXT("WF Trailing ")).TotalMatchCount,
						TEXT("And trims it unescaped, the text then lacking its space")));
				});
		}
	};
}
