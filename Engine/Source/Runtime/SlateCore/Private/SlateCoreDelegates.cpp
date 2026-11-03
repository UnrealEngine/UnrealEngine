// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateCoreDelegates.h"
#include "SlateCoreDelegatesPrivate.h"

FSlateCoreDelegates::FOnWidgetInvalidated::RegistrationType& FSlateCoreDelegates::OnWidgetInvalidated()
{
	return UE::SlateCore::Private::OnWidgetInvalidatedDelegate;
}

FSlateCoreDelegates::FOnBeginWidgetPaint::RegistrationType& FSlateCoreDelegates::OnBeginWidgetPaint()
{
	return UE::SlateCore::Private::OnBeginWidgetPaintDelegate;
}

FSlateCoreDelegates::FOnEndWindowPaint::RegistrationType& FSlateCoreDelegates::OnEndWindowPaint()
{
	return UE::SlateCore::Private::OnEndWindowPaintDelegate;
}
