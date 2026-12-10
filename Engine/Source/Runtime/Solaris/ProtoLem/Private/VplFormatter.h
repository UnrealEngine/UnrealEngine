// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Containers/Union.h"

#include "uLang/Syntax/VstNode.h" // for Vst::NodeType
#include "VplTile.h"

namespace Formatter
{
	class FFmt_Text
	{
	public:
		static FFmt_Text Divider(FText InText)
		{
			FFmt_Text NewDivider( InText, true, false );
			NewDivider.bIsDivider = true;
			return NewDivider;
		}

		FFmt_Text( FText InText, bool bInBold = false, bool bInIsCosmeticOnly = false)
		: Text(InText)
		, bBold(bInBold)
        , bIsCosmeticOnly(bInIsCosmeticOnly)
		, bIsDivider(false)
		{
		}

		const FText& GetText() const { return Text; }
		bool GetIsBold() const { return bBold; }
        bool GetIsCosmeticOnly() const { return bIsCosmeticOnly; }
		bool GetIsDivider() const { return bIsDivider; }

	private:
		FText Text;
		bool bBold : 1;
        bool bIsCosmeticOnly : 1;
		bool bIsDivider : 1;
	};

	class FFmt_TextChooser
	{
	public:
		FFmt_TextChooser(TArray<FText, TInlineAllocator<4>> InChoices, bool bInBold = false, bool bReferenceChildren = true)
		: Choices (InChoices)
		, bBold(bInBold)
		, bReferenceChildren(bReferenceChildren)
		{
		}

		const FText& Choose(uint8 ChoiceIndex) const { return Choices[ChoiceIndex]; }
		bool IsBold() const { return bBold; }
		bool ShouldReferenceChildren() const { return bReferenceChildren; }
	private:
		TArray<FText, TInlineAllocator<2>> Choices;
		bool bBold : 1;
		bool bReferenceChildren : 1;
	};

	class FFmt_Child
	{
	public:
		static FFmt_Child Run(uint8_t InTagToMatch = Verse::Vst::TagNone)
		{
			FFmt_Child NewFormatter(InTagToMatch);
			NewFormatter.bRepeats = true;
			return NewFormatter;
		}

		FFmt_Child() : FFmt_Child(Verse::Vst::TagNone) {}
		explicit FFmt_Child(uint8_t InTagToMatch)
		: TagToMatch(InTagToMatch)
		, bRepeats(false)
		{}
		FFmt_Child(const FFmt_Child&) = default;

		uint8_t GetTagToMatch() const { return TagToMatch; }
		bool GetRepeats() const { return bRepeats; }

	private:
		uint8_t TagToMatch;
		bool bRepeats;
	};

	
	class FFmt_Intrinsic {
	public:
	};

	class FFmt_Img
	{
	public:
		FFmt_Img(Verse::ETileSkin InTileSkin, FVector2D InRenderSize = FVector2D(10.0f, 10.0f), bool bInIsCosmeticOnly = false)
			: RenderSize(InRenderSize)
			, TileSkin(InTileSkin)
			, bIsCosmeticOnly(bInIsCosmeticOnly)
		{
		}

		const FVector2D GetTileSize() const { return RenderSize; }
		const Verse::ETileSkin GetTileSkin() const { return TileSkin; }
		const bool GetIsCosmeticOnly() const { return bIsCosmeticOnly; }

	private:
		FVector2D RenderSize;
		Verse::ETileSkin TileSkin;
		bool bIsCosmeticOnly;
	};


	class FFmt_Element;

	/**
	 * Override formatters based on type. If nothing matches, runs FFmt_Child.
	 * Intended usage : 
	 *     FFmt_Override(false).AddChoice( NodeType::Identifier, FFmt_Intrinsic )
	 *     
	 */
	class FFmt_Override
	{
	public:
		FFmt_Override(bool InRepeat)
			: bRepeats(InRepeat)
		{
		}

		FFmt_Override& AddOverride(Verse::Vst::NodeType NodeType);
		
		bool ShouldOverride(Verse::Vst::NodeType InType) const;

		bool GetRepeats() const { return bRepeats; }

	private:
		TArray<Verse::Vst::NodeType> TypesToMatch;
		bool bRepeats;
	};


	enum class EFmtType : uint8
	{
		Fmt_Text,
		Fmt_TextChooser,
		Fmt_Child,
		Fmt_Intrinsic,
		Fmt_Img,
		FFmt_Override
	};

	class FFmt_Element : public TUnion<FFmt_Text, FFmt_TextChooser, FFmt_Child, FFmt_Intrinsic, FFmt_Img, FFmt_Override>
	{
	public:
		FFmt_Element( const FText& InText ) : TUnion( FFmt_Text(InText) ){};
		FFmt_Element( FFmt_Text InText) : TUnion(InText) {};
		FFmt_Element( FFmt_TextChooser InChooser ) : TUnion(InChooser) {};
		FFmt_Element( FFmt_Img InImg ) : TUnion(InImg) {};
		FFmt_Element( FFmt_Child InChild ) : TUnion(InChild) {};
		FFmt_Element( FFmt_Intrinsic InIntrinsic ) : TUnion(InIntrinsic){};
		FFmt_Element( FFmt_Override InChooser) : TUnion(InChooser) {};
	};

	using FGroupElts = TArray<FFmt_Element, TInlineAllocator<2>>;
	class FGroup
	{
	public:
		FGroup(FGroupElts InElts)
			: Elts(InElts)
			, RequiredTag(FindRequiredTag(InElts))
			, bHasChildElement(HasChildElements(InElts))
			, bRepeat(ShouldRepeat(InElts))
		{
		}

		bool Repeats() const { return bRepeat; }
		bool RequiresChild() const { return bHasChildElement; }
		const FGroupElts& GetElts() const { return Elts; }
		uint8_t GetTagToMatch() const { return RequiredTag; }
		uint8_t NeedToMatchTag() const { return RequiredTag != Verse::Vst::TagNone; }

	private:
		static bool ShouldRepeat(const FGroupElts& InElts)
		{
			for (const auto& Elt : InElts)
			{
				if ((Elt.HasSubtype<FFmt_Child>() && Elt.GetSubtype<FFmt_Child>().GetRepeats()) ||
					(Elt.HasSubtype<FFmt_Override>() && Elt.GetSubtype<FFmt_Override>().GetRepeats()))
				{
					return true;
				}
			}
			return false;
		}

		static uint8_t FindRequiredTag(const FGroupElts& InElts)
		{
			for (const auto& Elt : InElts)
			{
				if (Elt.HasSubtype<FFmt_Child>())
				{
					return Elt.GetSubtype<FFmt_Child>().GetTagToMatch();
				}
			}

			return Verse::Vst::TagNone;
		}

		static bool HasChildElements(const FGroupElts& InElts)
		{
			bool bFoundChildElement = false;
			bool bRequiresChild = false;
			for (const auto& Elt : InElts)
			{
				if (Elt.HasSubtype<FFmt_TextChooser>())
				{
					bRequiresChild = ((FFmt_TextChooser*)&Elt)->ShouldReferenceChildren();
				}

				if (Elt.HasSubtype<FFmt_Child>() || Elt.HasSubtype<FFmt_Override>())
				{
					checkf(!bFoundChildElement, TEXT("A format group can have at most one Child or FFmt_Override."));
					bFoundChildElement = true;					
				}
			}
			
			checkf(!(bRequiresChild && !bFoundChildElement), TEXT("A format group references a Child, but does not include a Child or ChildRun"));

			return bFoundChildElement;
		}

		FGroupElts Elts;
		uint8_t RequiredTag = Verse::Vst::TagNone;
		bool bHasChildElement : 1;
		bool bRepeat : 1;
	};

	class FFormatter
	{
	public:
		FFormatter(Verse::Vst::NodeType InNodeType, TArray<FGroupElts> InSegments)
			: MyNodeType(InNodeType)
			, Groups(ConvertEltsToGroup(InSegments))
		{
		}

		Verse::Vst::NodeType GetNodeType() const{ return MyNodeType; }
		const TArray<FGroup>& GetGroups() const { return Groups; }
	private:
		static TArray<FGroup> ConvertEltsToGroup(const TArray<FGroupElts>& InSegments)
		{
			TArray<FGroup> Groups;
			Groups.Reserve(InSegments.Num());
			for (const FGroupElts& Segment : InSegments)
			{
				Groups.Emplace(Segment);
			}
			return Groups;			
		}
		Verse::Vst::NodeType MyNodeType;
		TArray<FGroup> Groups;
	};
}