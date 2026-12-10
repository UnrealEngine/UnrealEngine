// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Dialogs/SBuildProgress.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Styling/AppStyle.h"
#include "UnrealEdMisc.h"


SBuildProgressWidget::SBuildProgressWidget() 
{			
}

SBuildProgressWidget::~SBuildProgressWidget()
{
}

void SBuildProgressWidget::Construct( const FArguments& InArgs )
{
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
		.Padding(0.0f)
		[
			SNew( SVerticalBox )
			+SVerticalBox::Slot()
			.VAlign(VAlign_Top)
			.AutoHeight()
			.Padding(10.0f, 10.0f, 10.0f, 2.0f )
			[
				SNew(STextBlock)
				.Text(NSLOCTEXT("BuildProgress", "BuildStatusLabel", "Build Status"))
				.Font(FAppStyle::Get().GetFontStyle("HeadingExtraSmall"))
				.ColorAndOpacity(FAppStyle::Get().GetSlateColor("Colors.White"))
			]
			+ SVerticalBox::Slot()
			.VAlign(VAlign_Top)
			.AutoHeight()
			.Padding(10.0f, 2.0f)
			[
				SNew( STextBlock )
				.Text( this, &SBuildProgressWidget::OnGetBuildTimeText )
			]
			+ SVerticalBox::Slot()
			.VAlign(VAlign_Top)
			.AutoHeight()
			.Padding(10.0f, 0, 10.0f, 7.0f)
			[
				SNew( STextBlock )
				.Text( this, &SBuildProgressWidget::OnGetProgressText )
			]
			+SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			.AutoHeight()
			.Padding(10.0f, 1.0f)
			[
				SNew( STextBlock )
				.Text( NSLOCTEXT("BuildProgress", "BuildProgressLabel", "Build Progress") )
			]
			+SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			.AutoHeight()
			.Padding( 10.0f, 7.0f, 10.0f, 7.0f )
			[
				SNew(SProgressBar)
				.Percent( this, &SBuildProgressWidget::OnGetProgressFraction )	
			]
			+SVerticalBox::Slot()
			.Padding(15.0f, 10.0f)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Bottom)
			[
				SNew(SButton)
				.TextStyle(FAppStyle::Get(), "DialogButtonText")
				.Text( NSLOCTEXT("BuildProgress", "StopBuildButtonLabel", "Stop Build") )
				.IsEnabled( this, &SBuildProgressWidget::CanCancelBuild )
				.ToolTipText( this, &SBuildProgressWidget::OnGetStopBuildToolTipText )
				.OnClicked( this, &SBuildProgressWidget::OnStopBuild )
			]
		]
	];
}

FText SBuildProgressWidget::OnGetProgressText() const
{
	return ProgressStatusText;
}

void SBuildProgressWidget::UpdateProgressText()
{
	if( ProgressNumerator > 0 && ProgressDenominator > 0 )
	{
		FFormatNamedArguments Args;
		Args.Add( TEXT("StatusText"), BuildStatusText );
		Args.Add( TEXT("ProgressCompletePercentage"), FText::AsPercent( (float)ProgressNumerator/ProgressDenominator) );
		ProgressStatusText = FText::Format( NSLOCTEXT("BuildProgress", "ProgressStatusFormat", "{StatusText} ({ProgressCompletePercentage})"), Args );
	}
	else
	{
		ProgressStatusText = BuildStatusText;
	}
}

FText SBuildProgressWidget::OnGetBuildTimeText() const
{
	// Extrapolating from a sliver of the work gives absurd figures: 1 part in 10000 after 5 seconds reads as 13 hours.
	// Requiring a whole percent as well keeps the first estimate shown within a plausible range.
	constexpr double MinSecondsBeforeEstimate = 5.;
	constexpr double MinFractionBeforeEstimate = 0.01;

	const FTimespan Elapsed = GetElapsedBuildTime();
	const FText ElapsedText = FText::AsTimespan( Elapsed );

	// Callers are not required to keep the numerator within the denominator, and an overshoot would render as a
	// negative remaining time, so it takes the unadorned elapsed text below.
	const bool bCanEstimate = ProgressNumerator > 0 && ProgressNumerator < ProgressDenominator
		&& static_cast<double>( ProgressNumerator ) / ProgressDenominator >= MinFractionBeforeEstimate
		&& Elapsed.GetTotalSeconds() >= MinSecondsBeforeEstimate;

	if( bCanEstimate )
	{
		const double RemainingSeconds = Elapsed.GetTotalSeconds() * ( ProgressDenominator - ProgressNumerator ) / ProgressNumerator;
		const FText RemainingText = FText::AsTimespan( FTimespan::FromSeconds( RemainingSeconds ) );
		return FText::Format( NSLOCTEXT("BuildProgress", "ElapsedAndRemainingFormat", "Elapsed {0}, ~{1} remaining"), ElapsedText, RemainingText );
	}

	return FText::Format( NSLOCTEXT("BuildProgress", "ElapsedFormat", "Elapsed {0}"), ElapsedText );
}

TOptional<float> SBuildProgressWidget::OnGetProgressFraction() const
{
	// Only show a percentage if there is something interesting to report
	if( ProgressNumerator > 0 && ProgressDenominator > 0 )
	{
		return (float)ProgressNumerator/ProgressDenominator;
	}
	else
	{
		// Return non-value to indicate marquee mode
		// for the progress bar.
		return TOptional<float>();
	}
}

void SBuildProgressWidget::SetBuildType(EBuildType InBuildType)
{
	BuildType = InBuildType;
}

FTimespan SBuildProgressWidget::GetElapsedBuildTime() const
{
	return FDateTime::Now() - BuildStartTime;
}

FText SBuildProgressWidget::BuildElapsedTimeText() const
{
	return FText::AsTimespan( GetElapsedBuildTime() );
}

void SBuildProgressWidget::SetBuildStatusText( const FText& StatusText )
{
	// Only update the text if we haven't canceled the build.
	if( !bStoppingBuild )
	{
		BuildStatusText = StatusText;
		UpdateProgressText();
	}
}

void SBuildProgressWidget::SetBuildProgressPercent( int32 InProgressNumerator, int32 InProgressDenominator )
{
	// Only update the progress bar if we haven't canceled the build.
	if( !bStoppingBuild )
	{
		ProgressNumerator = InProgressNumerator;
		ProgressDenominator = InProgressDenominator;
		UpdateProgressText();
	}
}

void SBuildProgressWidget::MarkBuildStartTime()
{
	BuildStartTime = FDateTime::Now();
}

bool SBuildProgressWidget::CanCancelBuild() const
{
	// Nothing under NavigationSystem reads GetMapBuildCancelled, and feeding input to its wait loop would let fresh
	// dirty tiles keep that loop from draining.
	return BuildType != BUILDTYPE_Paths;
}

FText SBuildProgressWidget::OnGetStopBuildToolTipText() const
{
	return CanCancelBuild()
		? FText::GetEmpty()
		: NSLOCTEXT("BuildProgress", "StopBuildUnavailableToolTip", "Navigation builds cannot be canceled.");
}

FReply SBuildProgressWidget::OnStopBuild()
{
	FUnrealEdMisc::Get().SetMapBuildCancelled( true );
	
	SetBuildStatusText( NSLOCTEXT("UnrealEd", "StoppingMapBuild", "Stopping Map Build...") );

	bStoppingBuild = true;

	return FReply::Handled();
}
