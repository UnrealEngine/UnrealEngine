// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"

struct FArtifactAgreement;

namespace UE::ArtifactDownloadManager
{
/** Longest agreement id the service or a caller may hand us. */
inline constexpr int32 MaxAgreementIdLength = 128;

/** 1 to MaxAgreementIdLength ASCII letters, digits or - _ . ~, and not . or .. */
bool IsValidAgreementId(FStringView Id);

/** True when the id passes IsValidAgreementId and the version is 1 or more. */
bool IsValidAgreement(const FArtifactAgreement& Agreement);
} // namespace UE::ArtifactDownloadManager
