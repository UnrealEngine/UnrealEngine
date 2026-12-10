// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Application/SlateApplicationBase.h"
#include "Fonts/FontCache.h"
#include "Fonts/IFontCoreHost.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Rendering/SlateRenderer.h"
#include "SlateGlobals.h"

CSV_DECLARE_CATEGORY_MODULE_EXTERN(SLATECORE_API, Slate);

// The font code reaches back into Slate only through IFontCoreHost.
// Slate's host is registered by a static initializer, so that it is in place in targets that never start the module,
// such as low-level tests. Slate.Core.Fonts.FontCoreHost checks that it is registered.
namespace UE::Slate::Private
{
	static struct FSlateFontCoreHost final : UE::FontCore::IFontCoreHost
	{
		FSlateFontCoreHost()
		{
			UE::FontCore::SetFontCoreHost(this);
		}

		virtual void OnFontFaceAdded() override
		{
#if WITH_EDITOR
			// Regenerate the text layouts that may use the new face.
			GSlateLayoutGeneration++;
#endif
		}

		virtual bool InvalidateTextLayouts() override
		{
			if (!FSlateApplicationBase::IsInitialized())
			{
				return false;
			}
			FSlateApplicationBase::Get().InvalidateAllWidgets(false);
			GSlateLayoutGeneration++;
			return true;
		}

		virtual void OnFontCacheFlushed() override
		{
			// Ensure all invalidation panels are cleared of cached widgets
			if (FSlateApplicationBase::IsInitialized())
			{
				FSlateApplicationBase::Get().InvalidateAllWidgets(false);
			}
		}

		virtual void OnSdfTextEnablementChanged() override
		{
			if (FSlateApplicationBase::IsInitialized())
			{
				if (const FSlateRenderer* Renderer = FSlateApplicationBase::Get().GetRenderer())
				{
					Renderer->GetFontCache()->RequestFlushCache(TEXT("Value of UI.SlateSDFText.Enable changed."));
				}
			}
		}

		virtual bool UseSharedBreakIterator() const override
		{
			return GSlateUseSharedBreakIterator;
		}

#if CSV_PROFILER_STATS
		virtual uint32 GetCsvCategoryIndex() const override
		{
			return CSV_CATEGORY_INDEX(Slate);
		}
#endif
	} GSlateFontCoreHost;
}
