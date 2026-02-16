// Copyright Epic Games, Inc. All Rights Reserved.

#include "Toolkits/MediaPlayerEditorToolkitMediaPlayerBase.h"

#include "Framework/Commands/UICommandList.h"
#include "MediaPlayer.h"
#include "MediaPlaylist.h"
#include "Models/MediaPlayerEditorCommands.h"
#include "UObject/UObjectGlobals.h"

FMediaPlayerEditorToolkitMediaPlayerBase::FMediaPlayerEditorToolkitMediaPlayerBase(const TSharedRef<ISlateStyle>& InStyle)
	: FMediaPlayerEditorToolkitBase(InStyle)
	, MediaPlayer(nullptr)
{
}

void FMediaPlayerEditorToolkitMediaPlayerBase::OnClose()
{
	if (MediaPlayer != nullptr)
	{
		MediaPlayer->Close();
	}
}

void FMediaPlayerEditorToolkitMediaPlayerBase::AddReferencedObjects(FReferenceCollector& InCollector)
{
	InCollector.AddReferencedObject(MediaPlayer);
}

float FMediaPlayerEditorToolkitMediaPlayerBase::GetForwardRate() const
{
	float Rate = MediaPlayer->GetRate();

	if (Rate < 1.0f)
	{
		Rate = 1.0f;
	}

	return 2.0f * Rate;
}

float FMediaPlayerEditorToolkitMediaPlayerBase::GetReverseRate() const
{
	float Rate = MediaPlayer->GetRate();

	if (Rate > -1.0f)
	{
		return -1.0f;
	}

	return 2.0f * Rate;
}

void FMediaPlayerEditorToolkitMediaPlayerBase::BindCommands()
{
	const FMediaPlayerEditorCommands& Commands = FMediaPlayerEditorCommands::Get();

	ToolkitCommands->MapAction(
		Commands.CloseMedia,
		FExecuteAction::CreateLambda([this] { MediaPlayer->Close(); }),
		FCanExecuteAction::CreateLambda([this] { return !MediaPlayer->GetUrl().IsEmpty(); })
	);

	ToolkitCommands->MapAction(
		Commands.ForwardMedia,
		FExecuteAction::CreateLambda([this]{ MediaPlayer->SetRate(GetForwardRate()); }),
		FCanExecuteAction::CreateLambda([this]{ return MediaPlayer->IsReady() && MediaPlayer->SupportsRate(GetForwardRate(), false); })
	);

	ToolkitCommands->MapAction(
		Commands.NextMedia,
		FExecuteAction::CreateLambda([this]{ MediaPlayer->Next(); }),
		FCanExecuteAction::CreateLambda([this]{ return (MediaPlayer->GetPlaylistRef().Num() > 1); })
	);

	ToolkitCommands->MapAction(
		Commands.PauseMedia,
		FExecuteAction::CreateLambda([this]{ MediaPlayer->Pause(); }),
		FCanExecuteAction::CreateLambda([this]{ return MediaPlayer->CanPause() && !MediaPlayer->IsPaused(); })
	);

	ToolkitCommands->MapAction(
		Commands.PlayMedia,
		FExecuteAction::CreateLambda([this]{ MediaPlayer->Play(); }),
		FCanExecuteAction::CreateLambda([this]{ return MediaPlayer->IsReady() && (!MediaPlayer->IsPlaying() || (MediaPlayer->GetRate() != 1.0f)); })
	);

	ToolkitCommands->MapAction(
		Commands.TogglePlayPauseMedia,
		FExecuteAction::CreateLambda(
			[this]
			{
				if (MediaPlayer->IsPlaying())
				{
					MediaPlayer->Pause();
				}
				else
				{
					MediaPlayer->Play();
				}
			}),
		FCanExecuteAction::CreateLambda([this] { return MediaPlayer->IsReady(); })
	);

	ToolkitCommands->MapAction(
		Commands.PreviousMedia,
		FExecuteAction::CreateLambda([this]{ MediaPlayer->Previous(); }),
		FCanExecuteAction::CreateLambda([this]{ return (MediaPlayer->GetPlaylistRef().Num() > 1); })
	);

	ToolkitCommands->MapAction(
		Commands.ReverseMedia,
		FExecuteAction::CreateLambda([this]{ MediaPlayer->SetRate(GetReverseRate()); } ),
		FCanExecuteAction::CreateLambda([this]{ return MediaPlayer->IsReady() && MediaPlayer->SupportsRate(GetReverseRate(), false); })
	);

	ToolkitCommands->MapAction(
		Commands.RewindMedia,
		FExecuteAction::CreateLambda([this]{ MediaPlayer->Rewind(); }),
		FCanExecuteAction::CreateLambda([this]{ return MediaPlayer->IsReady() && MediaPlayer->SupportsSeeking() && MediaPlayer->GetTime() > FTimespan::Zero(); })
	);

	ToolkitCommands->MapAction(
		Commands.FastForwardMedia,
		FExecuteAction::CreateLambda([this] { MediaPlayer->Seek(MediaPlayer->GetDuration()); }),
		FCanExecuteAction::CreateLambda([this] { return MediaPlayer->IsReady() && MediaPlayer->SupportsSeeking(); })
	);

	static const FTimespan TenSeconds = FTimespan::FromSeconds(10.f);

	ToolkitCommands->MapAction(
		Commands.StepBackward,
		FExecuteAction::CreateLambda([this] 
			{
				// TODO: Convert to underlying media player command when framework support is added.
				const float FrameRate = MediaPlayer->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);

				if (!FMath::IsNearlyZero(FrameRate))
				{
					MediaPlayer->Seek(MediaPlayer->GetTime() - FTimespan::FromSeconds(1.f / FrameRate));
				}
			}
		),
		FCanExecuteAction::CreateLambda([this] { return MediaPlayer->IsReady() && MediaPlayer->IsPaused() && MediaPlayer->SupportsSeeking(); })
	);

	ToolkitCommands->MapAction(
		Commands.JumpBackward,
		FExecuteAction::CreateLambda(
			[this]
			{
				const FTimespan CurrentTime = MediaPlayer->GetTime();

				if (CurrentTime <= TenSeconds)
				{
					MediaPlayer->Seek(0);
				}
				else
				{
					MediaPlayer->Seek(MediaPlayer->GetTime() - FTimespan::FromSeconds(10.f));
				}
			}),
		FCanExecuteAction::CreateLambda([this] { return MediaPlayer->IsReady() && MediaPlayer->SupportsSeeking(); })
	);

	ToolkitCommands->MapAction(
		Commands.StepForward,
		FExecuteAction::CreateLambda([this] 
			{
				// TODO: Convert to underlying media player command when framework support is added.
				const float FrameRate = MediaPlayer->GetVideoTrackFrameRate(INDEX_NONE, INDEX_NONE);

				if (!FMath::IsNearlyZero(FrameRate))
				{
					MediaPlayer->Seek(MediaPlayer->GetTime() + FTimespan::FromSeconds(1.f / FrameRate));
				}
			}
		),
		FCanExecuteAction::CreateLambda([this] { return MediaPlayer->IsReady() && MediaPlayer->IsPaused() && MediaPlayer->SupportsSeeking(); })
	);

	ToolkitCommands->MapAction(
		Commands.JumpForward,
		FExecuteAction::CreateLambda(
			[this]
			{
				const FTimespan CurrentTime = MediaPlayer->GetTime();
				const FTimespan Duration = MediaPlayer->GetDuration();

				if ((Duration - CurrentTime) <= TenSeconds)
				{
					MediaPlayer->Seek(Duration);
				}
				else
				{
					MediaPlayer->Seek(MediaPlayer->GetTime() + FTimespan::FromSeconds(10.f));
				}
			}),
		FCanExecuteAction::CreateLambda([this] { return MediaPlayer->IsReady() && MediaPlayer->SupportsSeeking(); })
	);
}
