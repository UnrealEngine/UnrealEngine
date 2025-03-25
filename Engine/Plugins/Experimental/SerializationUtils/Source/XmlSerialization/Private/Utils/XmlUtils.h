// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Build.h"
#include "Misc/CString.h"
#include "XmlSerializationDefines.h"

#include "MaterialXFormat/External/PugiXML/pugixml.hpp"

/**
 * Pugi can be compiled either in WChar mode (recommended) or Ansi mode.
 * Since we use the version shipped in MaterialXFormat (for now), we don't have a choice
 * to use that config, i.e. ainsi mode, but ideally we could have an independent
 * pugi third party lib in wchar mode. In the mean time, these macro are used to
 * make the code easy to change.
 */
#ifdef PUGIXML_WCHAR_MODE
#	define	STRING_CAST_UE_TO_PUGI(InString) InString
#	define STRING_CAST_PUGI_TO_UE(InString) InString
#else
#	define STRING_CAST_UE_TO_PUGI(InString) StringCast<ANSICHAR>(InString).Get() 
#	define STRING_CAST_PUGI_TO_UE(InString) StringCast<TCHAR>(InString).Get()
#endif

namespace UE::XmlSerialization::Private::Utils
{
	// Helper for pretty log
	inline FString GetInfo(const mxpugi::xml_node& XmlElement)
	{
		const mxpugi::xml_attribute NameAttrib = XmlElement.attribute("Name");
		if (!NameAttrib.empty())
		{
			return FString::Printf(TEXT("%s Name=\"%s\""), STRING_CAST_PUGI_TO_UE(XmlElement.name()), STRING_CAST_PUGI_TO_UE(NameAttrib.as_string()));
		}
		else
		{
			return FString(XmlElement.name());
		}
	}

	inline bool IsElementA(const mxpugi::xml_node& Element, const TCHAR* TagName)
	{
		return (FCStringAnsi::Strcmp(Element.name(), STRING_CAST_UE_TO_PUGI(TagName)) == 0) ? true : false;
	}

	inline bool IsElementShouldBe(const mxpugi::xml_node& Element, const TCHAR* TagName)
	{
		const mxpugi::xml_attribute HackAttrib = Element.attribute("__HACK_SHOULD_BE__");
		if (!HackAttrib.empty())
		{
			return (FCStringAnsi::Strcmp(HackAttrib.as_string(), STRING_CAST_UE_TO_PUGI(TagName)) == 0) ? true : false;
		}
		return false;
	}
	
	inline mxpugi::xml_encoding ToPugiEncoding(EXmlSerializationEncoding InEncoding)
	{
		switch (InEncoding)
		{
		case EXmlSerializationEncoding::Utf8:
			return mxpugi::encoding_utf8;
		case EXmlSerializationEncoding::Utf16_Le:
			return mxpugi::encoding_utf16_le;
		case EXmlSerializationEncoding::Utf16_Be:
			return mxpugi::encoding_utf16_be;
		case EXmlSerializationEncoding::Utf16:
			return mxpugi::encoding_utf16;
		case EXmlSerializationEncoding::Utf32_Le:
			return mxpugi::encoding_utf32_le;
		case EXmlSerializationEncoding::Utf32_Be:
			return mxpugi::encoding_utf32_be;
		case EXmlSerializationEncoding::Utf32:
			return mxpugi::encoding_utf32;
		case EXmlSerializationEncoding::WChar:
			return mxpugi::encoding_wchar;
		default:
			return mxpugi::encoding_utf8;
		}
	}
}