// Copyright Epic Games, Inc. All Rights Reserved.

#include "Player/NDIMetadataFrame.h"

namespace UE::NDIMedia::Metadata
{
	FString EscapeText(const FString& InText)
	{
		// The ampersand is replaced first: doing it later would escape the ampersands introduced by
		// the other replacements a second time.
		return InText
			.Replace(TEXT("&"), TEXT("&amp;"))
			.Replace(TEXT("\""), TEXT("&quot;"))
			.Replace(TEXT("'"), TEXT("&apos;"))
			.Replace(TEXT("<"), TEXT("&lt;"))
			.Replace(TEXT(">"), TEXT("&gt;"));
	}

	FString BuildElement(const FString& InElement, const FString& InElementData)
	{
		return TEXT("<") + InElement + TEXT(">") + EscapeText(InElementData) + TEXT("</") + InElement + TEXT(">");
	}

	FString BuildElement(const FString& InElement, const TMap<FString, FString>& InAttributes)
	{
		FString Data = TEXT("<") + InElement;

		for (const TPair<FString, FString>& Attribute : InAttributes)
		{
			Data += TEXT(" ") + Attribute.Key + TEXT("=\"") + EscapeText(Attribute.Value) + TEXT("\"");
		}

		Data += TEXT("/>");

		return Data;
	}
}
