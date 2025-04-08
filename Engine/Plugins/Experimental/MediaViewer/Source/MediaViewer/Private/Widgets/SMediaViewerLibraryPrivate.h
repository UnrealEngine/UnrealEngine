// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

struct FMediaViewerLibraryGroup;

namespace UE::MediaViewer
{
	class FMediaImageViewer;
	enum class EMediaImageViewerPosition : uint8;
}

namespace UE::MediaViewer::Private
{

class FMediaViewerLibrary;
class SMediaViewerLibrary;
struct FMediaViewerDelegates;

class SMediaViewerLibraryPrivate : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SMediaViewerLibraryPrivate, SCompoundWidget)

	SLATE_BEGIN_ARGS(SMediaViewerLibraryPrivate)
		{}
	SLATE_END_ARGS()

public:
	SMediaViewerLibraryPrivate();
	virtual ~SMediaViewerLibraryPrivate() = default;

	void Construct(const FArguments& InArgs, const TSharedPtr<FMediaViewerDelegates>& InDelegates);

	TSharedRef<FMediaViewerLibrary> GetLibrary() const;

	void OnImageViewerOpened(const TSharedRef<FMediaImageViewer>& InImageViewer);

protected:
	TSharedPtr<SMediaViewerLibrary> Library;

	void AddColors();
};

} // UE::MediaViewer::Private
