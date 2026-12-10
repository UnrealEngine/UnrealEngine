// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/AddressSelection.h"
#include <catch2/catch_test_macros.hpp>

using namespace UE::Net::AddressSelection;

namespace
{
	FRaceCandidate V6(int32 Id) { FRaceCandidate C; C.Id = Id; C.Family = EAddressFamily::IPv6; return C; }
	FRaceCandidate V4(int32 Id) { FRaceCandidate C; C.Id = Id; C.Family = EAddressFamily::IPv4; return C; }

	FRaceConfig DefaultConfig()
	{
		FRaceConfig Config;
		// The timings below assume a constant 30 ms stagger in both modes; the multiplier and the table delay have their own cases.
		Config.ConnectionAttemptDelaySeconds = 0.030;
		Config.TableConnectionAttemptDelaySeconds = 0.030;
		Config.ConnectionAttemptDelayMultiplier = 1.0;
		Config.Sanitize();
		return Config;
	}
}

TEST_CASE("Net::AddressSelection::Race::SendOrderInterleavesPreferredFirst", "[Net][AddressSelection]")
{
	const TArray<FRaceCandidate> Candidates = { V4(0), V4(1), V6(2) };
	CHECK(BuildSendOrder(Candidates, EAddressFamily::IPv6) == TArray<int32>({ 2, 0, 1 }));
	CHECK(BuildSendOrder(Candidates, EAddressFamily::IPv4) == TArray<int32>({ 0, 2, 1 }));
}

TEST_CASE("Net::AddressSelection::Race::PreferredFamilyFollowsTheLowestLiveMeasurement", "[Net][AddressSelection]")
{
	// IPv4 is the lowest measurement, but it is demoted: the measurement that counts is IPv6's.
	FRaceCandidate DemotedV4 = V4(0);
	DemotedV4.TableMinRttSeconds = 0.020;
	DemotedV4.bDemoted = true;
	FRaceCandidate MeasuredV6 = V6(1);
	MeasuredV6.TableMinRttSeconds = 0.045;
	CHECK(ChoosePreferredFamily({ DemotedV4, MeasuredV6, V4(2) }, EAddressFamily::IPv4) == EAddressFamily::IPv6);
	// Nothing live measured: the hint decides.
	CHECK(ChoosePreferredFamily({ DemotedV4, V6(1), V4(2) }, EAddressFamily::IPv4) == EAddressFamily::IPv4);
	// Equal measurements tie to IPv6 whichever comes first.
	FRaceCandidate MeasuredV4 = V4(0);
	MeasuredV4.TableMinRttSeconds = 0.045;
	CHECK(ChoosePreferredFamily({ MeasuredV4, MeasuredV6 }, EAddressFamily::IPv4) == EAddressFamily::IPv6);
}

TEST_CASE("Net::AddressSelection::Race::SendOrderPutsDemotedLast", "[Net][AddressSelection]")
{
	FRaceCandidate Dead = V6(0);
	Dead.bDemoted = true;
	const TArray<FRaceCandidate> Candidates = { Dead, V4(1) };
	CHECK(BuildSendOrder(Candidates, EAddressFamily::IPv6) == TArray<int32>({ 1, 0 }));
}

TEST_CASE("Net::AddressSelection::Race::AttemptsAreStaggeredByCAD", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.GetMode() == ERaceMode::Handshake);
	CHECK(Race.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Race.Tick(0.010).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.029).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.031).SendInitialPacketTo == TArray<int32>({ 1 }));
	CHECK(Race.Tick(0.100).SendInitialPacketTo.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Race::EachAttemptInFlightMultipliesTheDelayBeforeTheNext", "[Net][AddressSelection]")
{
	FRaceConfig Config = DefaultConfig();
	Config.ConnectionAttemptDelayMultiplier = 2.0;
	Config.Sanitize();
	// Four unanswered candidates start at 0, 30, 90 and 210 ms: each start doubles the wait for the next.
	FAddressRace Race({ V6(0), V4(1), V6(2), V4(3) }, EAddressFamily::IPv6, Config);
	CHECK(Race.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Race.Tick(0.029).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.030).SendInitialPacketTo == TArray<int32>({ 1 }));
	CHECK(Race.Tick(0.089).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.090).SendInitialPacketTo == TArray<int32>({ 2 }));
	CHECK(Race.Tick(0.209).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.210).SendInitialPacketTo == TArray<int32>({ 3 }));
}

TEST_CASE("Net::AddressSelection::Race::FirstAnswerWinsAndStopsFurtherSends", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnAnswer(0, 0.020);
	const FRaceEvents Events = Race.Tick(0.020);
	REQUIRE(Events.Winner.IsSet());
	CHECK(Events.Winner.GetValue() == 0);
	// IPv4 is never sent.
	CHECK(Race.Tick(0.035).SendInitialPacketTo.IsEmpty());
	CHECK(Race.GetHandshakeRttSeconds(0) == TOptional<double>(0.020));
}

TEST_CASE("Net::AddressSelection::Race::SlowerPreferredFamilyThatAnswersIsNotDemoted", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	// IPv4 answers first, 30 ms RTT.
	Race.OnAnswer(1, 0.060);
	CHECK(Race.Tick(0.060).Winner.GetValue() == 1);
	// IPv6 answers late (100 ms RTT), within the grace period: slower, but up, so the next race tries it again.
	Race.OnAnswer(0, 0.100);
	FRaceEvents End = Race.Tick(0.060 + 0.200 + 0.001);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote.IsEmpty());
	CHECK(Race.GetHandshakeRttSeconds(0) == TOptional<double>(0.100));
}

TEST_CASE("Net::AddressSelection::Race::TheLosersAnswerEndsTheRaceBeforeTheGracePeriodDoes", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.060);
	CHECK(Race.Tick(0.060).Winner.GetValue() == 1);
	// The loser is still in flight: the race stays open.
	CHECK_FALSE(Race.Tick(0.090).bGracePeriodOver);
	// Its answer, 40 ms into the 200 ms grace period, ends the race.
	Race.OnAnswer(0, 0.100);
	FRaceEvents End = Race.Tick(0.100);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote.IsEmpty());
	CHECK(Race.GetHandshakeRttSeconds(0) == TOptional<double>(0.100));
}

TEST_CASE("Net::AddressSelection::Race::ALoneCandidatesAnswerEndsTheRace", "[Net][AddressSelection]")
{
	FAddressRace Race({ V4(0) }, EAddressFamily::IPv4, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnAnswer(0, 0.020);
	FRaceEvents End = Race.Tick(0.020);
	CHECK(End.Winner.GetValue() == 0);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Race::AResendReturnsAFailedCandidateToTheRace", "[Net][AddressSelection]")
{
	// A server that has not bound its port yet answers with an ICMP unreachable error. The owner's resend reaches it once it listens.
	FAddressRace Race({ V4(0) }, EAddressFamily::IPv4, DefaultConfig());
	(void)Race.Tick(0.0);
	CHECK_FALSE(Race.HadHardFailure(0));
	Race.OnHardFailure(0);
	CHECK(Race.HasFailed(0));
	CHECK(Race.HasAllCandidatesFailed());
	CHECK_FALSE(Race.IsLost());
	CHECK(Race.Tick(0.010).SendInitialPacketTo.IsEmpty());

	CHECK(Race.OnResend() == TArray<int32>({ 0 }));
	CHECK_FALSE(Race.HasFailed(0));
	CHECK(Race.HadHardFailure(0));

	Race.OnAnswer(0, 1.010);
	CHECK(Race.Tick(1.010).Winner.GetValue() == 0);
	CHECK_FALSE(Race.GetHandshakeRttSeconds(0).IsSet());
}

TEST_CASE("Net::AddressSelection::Race::AResendReturnsAFailedCandidateWhileAnotherIsInFlight", "[Net][AddressSelection]")
{
	// The first candidate never answers and never fails; the second fails while the server is not listening.
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnHardFailure(1);
	CHECK_FALSE(Race.HasAllCandidatesFailed());
	CHECK(Race.OnResend() == TArray<int32>({ 0, 1 }));
	Race.OnAnswer(1, 1.040);
	CHECK(Race.Tick(1.040).Winner.GetValue() == 1);
}

TEST_CASE("Net::AddressSelection::Race::AnAnswerReturnsAFailedCandidateToTheRace", "[Net][AddressSelection]")
{
	// The ICMP error of a send that reached the port before the server bound it arrives after the resend, and before the challenge that
	// answers the resend.
	FAddressRace Race({ V4(0) }, EAddressFamily::IPv4, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnHardFailure(0);
	(void)Race.OnResend();
	Race.OnHardFailure(0);
	CHECK(Race.HasFailed(0));
	CHECK(Race.CanReturnToRace(0));

	Race.OnAnswer(0, 1.010);
	CHECK_FALSE(Race.HasFailed(0));
	CHECK_FALSE(Race.CanReturnToRace(0));
	CHECK(Race.Tick(1.010).Winner.GetValue() == 0);
	CHECK_FALSE(Race.GetHandshakeRttSeconds(0).IsSet());
}

TEST_CASE("Net::AddressSelection::Race::AnAnswerToTheFirstSendOfAFailedCandidateYieldsAnRtt", "[Net][AddressSelection]")
{
	FAddressRace Race({ V4(0) }, EAddressFamily::IPv4, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnHardFailure(0);
	Race.OnAnswer(0, 0.020);
	CHECK(Race.Tick(0.020).Winner.GetValue() == 0);
	CHECK(Race.GetHandshakeRttSeconds(0) == TOptional<double>(0.020));
	CHECK(Race.HadHardFailure(0));
}

TEST_CASE("Net::AddressSelection::Race::AnAnswerAfterTheWinLeavesAFailedCandidateOut", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.040);
	Race.OnHardFailure(0);
	CHECK_FALSE(Race.CanReturnToRace(0));
	Race.OnAnswer(0, 0.050);
	CHECK(Race.HasFailed(0));
	CHECK_FALSE(Race.HasAnswered(0));
}

TEST_CASE("Net::AddressSelection::Race::WithoutRetriesAnAnswerLeavesAFailedCandidateOut", "[Net][AddressSelection]")
{
	FRaceConfig Config = DefaultConfig();
	Config.bRetryHardFailures = false;
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, Config);
	(void)Race.Tick(0.0);
	Race.OnHardFailure(0);
	CHECK_FALSE(Race.CanReturnToRace(0));
	Race.OnAnswer(0, 0.004);
	CHECK(Race.HasFailed(0));
	CHECK_FALSE(Race.Tick(0.004).Winner.IsSet());
}

TEST_CASE("Net::AddressSelection::Race::AnAnswerLeavesACandidateThatFailedBeforeItsFirstSendOut", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnHardFailure(1);
	CHECK_FALSE(Race.CanReturnToRace(1));
	Race.OnAnswer(1, 0.004);
	CHECK(Race.HasFailed(1));
	CHECK_FALSE(Race.Tick(0.004).Winner.IsSet());
}

TEST_CASE("Net::AddressSelection::Race::ACandidateThatHadAHardFailureIsNotDemoted", "[Net][AddressSelection]")
{
	// The lead fails, a resend returns it to the race, and it stays silent while the other family wins.
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnHardFailure(0);
	(void)Race.OnResend();
	Race.OnAnswer(1, 1.040);
	(void)Race.Tick(1.040);
	FRaceEvents End = Race.Tick(1.241);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote.IsEmpty());
	CHECK(End.SendInitialPacketTo.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Race::AResendAfterTheWinLeavesAFailedCandidateOut", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.040);
	Race.OnHardFailure(0);
	CHECK(Race.OnResend().IsEmpty());
	CHECK(Race.HasFailed(0));
}

TEST_CASE("Net::AddressSelection::Race::WithoutRetriesTheRaceIsLostOnceEveryCandidateHasFailed", "[Net][AddressSelection]")
{
	FRaceConfig Config = DefaultConfig();
	Config.bRetryHardFailures = false;
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, Config);
	(void)Race.Tick(0.0);
	Race.OnHardFailure(0);
	CHECK_FALSE(Race.IsLost());
	CHECK(Race.Tick(0.006).SendInitialPacketTo == TArray<int32>({ 1 }));
	Race.OnHardFailure(1);
	CHECK(Race.IsLost());
	CHECK(Race.OnResend().IsEmpty());
	FRaceEvents End = Race.Tick(0.010);
	CHECK(End.SendInitialPacketTo.IsEmpty());
	CHECK_FALSE(End.Winner.IsSet());
}

TEST_CASE("Net::AddressSelection::Race::AnUnsentCandidateDoesNotHoldTheRaceOpen", "[Net][AddressSelection]")
{
	// The first answer stops further sends, so the third candidate is never in flight; the race ends with the second candidate's answer.
	FAddressRace Race({ V6(0), V4(1), V6(2) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.040);
	CHECK(Race.Tick(0.040).Winner.GetValue() == 1);
	Race.OnAnswer(0, 0.050);
	FRaceEvents End = Race.Tick(0.050);
	CHECK(End.bGracePeriodOver);
}

TEST_CASE("Net::AddressSelection::Race::ASilentLeadIsSentToAgainAndDemotedAfterASecondGracePeriod", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.060);
	(void)Race.Tick(0.060);
	// The first grace period ends with a retry, not a demotion.
	FRaceEvents Retry = Race.Tick(0.261);
	CHECK(Retry.SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Retry.Demote.IsEmpty());
	CHECK_FALSE(Retry.bGracePeriodOver);
	CHECK_FALSE(Race.Tick(0.400).bGracePeriodOver);
	FRaceEvents End = Race.Tick(0.462);
	CHECK(End.bGracePeriodOver);
	CHECK(End.SendInitialPacketTo.IsEmpty());
	CHECK(End.Demote == TArray<int32>({ 0 }));
}

TEST_CASE("Net::AddressSelection::Race::ALeadThatAnswersTheRetryIsNotDemoted", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.060);
	(void)Race.Tick(0.060);
	REQUIRE(Race.Tick(0.261).SendInitialPacketTo == TArray<int32>({ 0 }));
	Race.OnAnswer(0, 0.300);
	// Nothing is in flight, so the second grace period ends at once; the answer to a resend yields no RTT.
	FRaceEvents End = Race.Tick(0.300);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote.IsEmpty());
	CHECK_FALSE(Race.GetHandshakeRttSeconds(0).IsSet());
}

TEST_CASE("Net::AddressSelection::Race::ALeadTheHandshakeAlreadyResentIsDemotedAtTheFirstGracePeriodsEnd", "[Net][AddressSelection]")
{
	// The owner's handshake resend counts as the second send.
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	CHECK(Race.OnResend() == TArray<int32>({ 0, 1 }));
	Race.OnAnswer(1, 1.040);
	(void)Race.Tick(1.040);
	FRaceEvents End = Race.Tick(1.241);
	CHECK(End.bGracePeriodOver);
	CHECK(End.SendInitialPacketTo.IsEmpty());
	CHECK(End.Demote == TArray<int32>({ 0 }));
}

TEST_CASE("Net::AddressSelection::Race::NonPreferredLoserRecordsNothing", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(0, 0.040);
	(void)Race.Tick(0.040);
	FRaceEvents End = Race.Tick(0.241);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Race::ResendGoesOnlyToUnansweredCandidates", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(0, 0.040);
	CHECK(Race.OnResend() == TArray<int32>({ 1 }));
	// The answered candidate keeps its RTT; the resent one yields none.
	CHECK(Race.GetHandshakeRttSeconds(0) == TOptional<double>(0.040));
	Race.OnAnswer(1, 1.020);
	CHECK_FALSE(Race.GetHandshakeRttSeconds(1).IsSet());
}

TEST_CASE("Net::AddressSelection::Race::AHardFailureBeforeTheSendSkipsTheCandidate", "[Net][AddressSelection]")
{
	// The candidate's socket is gone before its turn: the race never sends it and the next start does not wait on it.
	FAddressRace Race({ V6(0), V4(1), V6(2) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	Race.OnHardFailure(1);
	CHECK(Race.HasFailed(1));
	CHECK(Race.Tick(0.031).SendInitialPacketTo == TArray<int32>({ 2 }));
	CHECK(Race.Tick(0.100).SendInitialPacketTo.IsEmpty());
	// A resend does not return a candidate that was never sent.
	CHECK(Race.OnResend() == TArray<int32>({ 0, 2 }));
	CHECK(Race.HasFailed(1));
}

TEST_CASE("Net::AddressSelection::Race::AStartStepNeverExceedsTwoSeconds", "[Net][AddressSelection]")
{
	FRaceConfig Config;
	Config.ConnectionAttemptDelaySeconds = 1.0;
	Config.ConnectionAttemptDelayMultiplier = 8.0;
	Config.Sanitize();
	FAddressRace Race({ V6(0), V4(1), V6(2) }, EAddressFamily::IPv6, Config);
	CHECK(Race.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Race.Tick(0.999).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(1.0).SendInitialPacketTo == TArray<int32>({ 1 }));
	// Two in flight: the cap holds 1 s times the multiplier to 2 s.
	CHECK(Race.Tick(2.999).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(3.0).SendInitialPacketTo == TArray<int32>({ 2 }));
}

TEST_CASE("Net::AddressSelection::Race::ResentCandidatesYieldNoHandshakeRtt", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	(void)Race.OnResend();
	// The owner may not know which packet an answer belongs to; the race remembers that these candidates were resent.
	Race.OnAnswer(1, 1.040);
	(void)Race.Tick(1.040);
	Race.OnAnswer(0, 1.100);
	FRaceEvents End = Race.Tick(1.241);
	CHECK(End.Demote.IsEmpty());
	CHECK_FALSE(Race.GetHandshakeRttSeconds(0).IsSet());
	CHECK_FALSE(Race.GetHandshakeRttSeconds(1).IsSet());
}

TEST_CASE("Net::AddressSelection::Race::HardFailureSkipsCandidate", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnHardFailure(0);
	// No need to wait out the CAD for a dead candidate.
	CHECK(Race.Tick(0.006).SendInitialPacketTo == TArray<int32>({ 1 }));
	Race.OnHardFailure(1);
	CHECK(Race.HasAllCandidatesFailed());
	// A resend returns both to the race.
	CHECK(Race.OnResend() == TArray<int32>({ 0, 1 }));
	CHECK_FALSE(Race.HasAllCandidatesFailed());
}

TEST_CASE("Net::AddressSelection::Race::HardFailureAfterAnswerIsStale", "[Net][AddressSelection]")
{
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnAnswer(0, 0.020);
	Race.OnHardFailure(0);
	CHECK(Race.HasAnswered(0));
	CHECK_FALSE(Race.HadHardFailure(0));
	CHECK(Race.GetHandshakeRttSeconds(0).IsSet());
	CHECK_FALSE(Race.HasAllCandidatesFailed());
}

TEST_CASE("Net::AddressSelection::Race::SingleFamilyListSendsOnlyFirstCandidateUntilCAD", "[Net][AddressSelection]")
{
	FAddressRace Race({ V4(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Race.Tick(0.029).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.031).SendInitialPacketTo == TArray<int32>({ 1 }));
}

TEST_CASE("Net::AddressSelection::Race::ConfigClamps", "[Net][AddressSelection]")
{
	FRaceConfig Config;
	Config.ConnectionAttemptDelaySeconds = 0.001;
	Config.Sanitize();
	CHECK(Config.ConnectionAttemptDelaySeconds == 0.010);
	Config.ConnectionAttemptDelaySeconds = 5.0;
	Config.Sanitize();
	CHECK(Config.ConnectionAttemptDelaySeconds == 2.0);
	// The grace period is at least a stagger plus a little: shorter, the second attempt could not answer before the race closed.
	Config.ConnectionAttemptDelaySeconds = 0.030;
	Config.GracePeriodSeconds = 0.0;
	Config.Sanitize();
	CHECK(Config.GracePeriodSeconds == 0.065);
	Config.ConnectionAttemptDelayMultiplier = 0.5;
	Config.Sanitize();
	CHECK(Config.ConnectionAttemptDelayMultiplier == 1.0);
	Config.ConnectionAttemptDelayMultiplier = 16.0;
	Config.Sanitize();
	CHECK(Config.ConnectionAttemptDelayMultiplier == 8.0);
}

TEST_CASE("Net::AddressSelection::Race::RttBands", "[Net][AddressSelection]")
{
	CHECK(WinnerRttBandMetric(0.0299) == EMetric::WinnerRttBandUnder30);
	CHECK(WinnerRttBandMetric(0.030) == EMetric::WinnerRttBandFrom30To60);
	CHECK(WinnerRttBandMetric(0.0599) == EMetric::WinnerRttBandFrom30To60);
	CHECK(WinnerRttBandMetric(0.060) == EMetric::WinnerRttBandFrom60To120);
	CHECK(WinnerRttBandMetric(0.120) == EMetric::WinnerRttBandOver120);
	CHECK(FCString::Strcmp(LexToString(EAddressFamily::IPv6), TEXT("IPv6")) == 0);
	CHECK(FCString::Strcmp(LexToString(ERaceMode::Table), TEXT("Table")) == 0);
	CHECK(FCString::Strcmp(LexToString(ERaceMode::Handshake), TEXT("Handshake")) == 0);
}

namespace
{
	FRaceCandidate V6T(int32 Id, double MinRtt) { FRaceCandidate C = V6(Id); C.TableMinRttSeconds = MinRtt; return C; }
	FRaceCandidate V4T(int32 Id, double MinRtt) { FRaceCandidate C = V4(Id); C.TableMinRttSeconds = MinRtt; return C; }
}

TEST_CASE("Net::AddressSelection::Race::TableModeOrdersByMinRttWithTiesToIPv6", "[Net][AddressSelection]")
{
	// IPv6 45 ms, IPv4 40 ms: the faster address, IPv4, wins.
	FAddressRace Race({ V4T(0, 0.040), V6T(1, 0.045) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.GetMode() == ERaceMode::Table);
	CHECK(Race.GetSendOrder() == TArray<int32>({ 0, 1 }));
	// Equal MinRTTs: the tie goes to IPv6.
	FAddressRace Race2({ V4T(0, 0.040), V6T(1, 0.040) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race2.GetSendOrder() == TArray<int32>({ 1, 0 }));
	// Two addresses of one family are ordered on their own measurements.
	FAddressRace Race3({ V6T(0, 0.050), V6T(1, 0.042), V4T(2, 0.045) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race3.GetSendOrder() == TArray<int32>({ 1, 2, 0 }));
}

TEST_CASE("Net::AddressSelection::Race::TableModeWaitsItsOwnDelayBeforeTheSecondAttempt", "[Net][AddressSelection]")
{
	// With every candidate measured the second attempt waits the table delay, not the handshake one; a lead that answers in time sends nothing more.
	FRaceConfig Config = DefaultConfig();
	Config.TableConnectionAttemptDelaySeconds = 0.250;
	FAddressRace Race({ V6T(0, 0.040), V4T(1, 0.060) }, EAddressFamily::IPv6, Config);
	CHECK(Race.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Race.Tick(0.030).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.249).SendInitialPacketTo.IsEmpty());
	CHECK(Race.Tick(0.250).SendInitialPacketTo == TArray<int32>({ 1 }));
	// An unmeasured candidate makes it a Handshake-mode race, which keeps the handshake delay.
	FAddressRace Mixed({ V6T(0, 0.040), V4(1) }, EAddressFamily::IPv6, Config);
	CHECK(Mixed.GetMode() == ERaceMode::Handshake);
	(void)Mixed.Tick(0.0);
	CHECK(Mixed.Tick(0.030).SendInitialPacketTo == TArray<int32>({ 1 }));
}

TEST_CASE("Net::AddressSelection::Race::TableModeFirstAnswerWinsWhateverTheOrderSaid", "[Net][AddressSelection]")
{
	// The lowest MinRTT goes first, but a quiet first candidate is passed over: the second's answer is taken as it arrives, not after a wait.
	FAddressRace Race({ V6T(0, 0.040), V4T(1, 0.060) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.GetSendOrder() == TArray<int32>({ 0, 1 }));
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.050);
	FRaceEvents E = Race.Tick(0.050);
	REQUIRE(E.Winner.IsSet());
	CHECK(E.Winner.GetValue() == 1);
	// The late answer from the one that was expected changes nothing.
	Race.OnAnswer(0, 0.070);
	CHECK(Race.GetWinner().GetValue() == 1);
}

TEST_CASE("Net::AddressSelection::Race::TableModeDemotedCandidateIsSentLast", "[Net][AddressSelection]")
{
	FRaceCandidate Dead = V6T(0, 0.040);
	Dead.bDemoted = true;
	FAddressRace Race({ Dead, V4T(1, 0.060) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.GetSendOrder() == TArray<int32>({ 1, 0 }));
	(void)Race.Tick(0.0);
	Race.OnAnswer(1, 0.040);
	FRaceEvents E = Race.Tick(0.040);
	REQUIRE(E.Winner.IsSet());
	CHECK(E.Winner.GetValue() == 1);
	CHECK(E.Demote.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Race::RaceDemotesAMeasuredLeaderStillInFlight", "[Net][AddressSelection]")
{
	// The lead candidate, measured and sent first, is still in flight when the grace period ends, and when the second one does: the race demotes it.
	FAddressRace Race({ V6T(0, 0.040), V4T(1, 0.060) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(1, 0.050);
	CHECK(Race.Tick(0.050).Winner.GetValue() == 1);
	CHECK(Race.Tick(0.251).SendInitialPacketTo == TArray<int32>({ 0 }));
	FRaceEvents End = Race.Tick(0.452);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote == TArray<int32>({ 0 }));
}

TEST_CASE("Net::AddressSelection::Race::MeasuredCandidatesLeadTheUnmeasuredAndDemotedOnesFollow", "[Net][AddressSelection]")
{
	// Two measured IPv6 addresses go first, lowest MinRTT first; the unmeasured interleave from the preferred family; the demoted one is last.
	FRaceCandidate Demoted = V4T(4, 0.010);
	Demoted.bDemoted = true;
	const TArray<FRaceCandidate> Candidates = { V6T(0, 0.100), V6T(1, 0.050), V4(2), V6(3), Demoted, V4(5) };
	CHECK(BuildSendOrder(Candidates, EAddressFamily::IPv4) == TArray<int32>({ 1, 0, 2, 3, 5, 4 }));
	CHECK(BuildSendOrder(Candidates, EAddressFamily::IPv6) == TArray<int32>({ 1, 0, 3, 2, 5, 4 }));
}

TEST_CASE("Net::AddressSelection::Race::MeasuredCandidatesAlternateFamiliesAfterTheFirst", "[Net][AddressSelection]")
{
	// The lowest measurement leads; the other family's lowest follows it, then each family's next in turn, so an outage of the leading family
	// costs one attempt. The IPv6 addresses run out after three: the IPv4 address left over closes the measured group, ahead of the unmeasured.
	const TArray<FRaceCandidate> Candidates = { V6T(0, 0.040), V6T(1, 0.045), V4T(2, 0.060), V4T(3, 0.070), V6T(4, 0.050), V4T(5, 0.080), V4(6), V4T(7, 0.090) };
	CHECK(BuildSendOrder(Candidates, EAddressFamily::IPv4) == TArray<int32>({ 0, 2, 1, 3, 4, 5, 7, 6 }));
	// A lower IPv4 measurement leads instead; the preferred family does not enter into the measured group.
	const TArray<FRaceCandidate> IPv4Leads = { V6T(0, 0.040), V4T(1, 0.030), V4T(2, 0.035) };
	CHECK(BuildSendOrder(IPv4Leads, EAddressFamily::IPv6) == TArray<int32>({ 1, 0, 2 }));
}

TEST_CASE("Net::AddressSelection::Race::OnlyUnansweredPreferredFamilyCandidatesAreDemotedWhenTheOtherFamilyWins", "[Net][AddressSelection]")
{
	// Two IPv6 candidates, one IPv4. IPv4 wins; the first IPv6 answered late (up, not demoted), the second never answered (demoted).
	FAddressRace Race({ V6(0), V6(1), V4(2) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.GetSendOrder() == TArray<int32>({ 0, 2, 1 }));
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	(void)Race.Tick(0.060);
	Race.OnAnswer(2, 0.070);
	REQUIRE(Race.Tick(0.070).Winner == TOptional<int32>(2));
	Race.OnAnswer(0, 0.090);
	CHECK(Race.Tick(0.271).SendInitialPacketTo == TArray<int32>({ 1 }));
	FRaceEvents End = Race.Tick(0.472);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote == TArray<int32>({ 1 }));
}

TEST_CASE("Net::AddressSelection::Race::NoDemotionWhenAnotherLeadFamilyCandidateWins", "[Net][AddressSelection]")
{
	// Two IPv6 candidates lead, one IPv4 between them. The second IPv6 answers while the first is still in flight: the lead family won, so
	// the grace period ends without demoting the first.
	FAddressRace Race({ V6(0), V6(1), V4(2) }, EAddressFamily::IPv6, DefaultConfig());
	CHECK(Race.GetSendOrder() == TArray<int32>({ 0, 2, 1 }));
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	(void)Race.Tick(0.060);
	Race.OnAnswer(1, 0.070);
	REQUIRE(Race.Tick(0.070).Winner == TOptional<int32>(1));
	FRaceEvents End = Race.Tick(0.271);
	CHECK(End.bGracePeriodOver);
	CHECK(End.Demote.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Race::GracePeriodDoesNotRenewADemotion", "[Net][AddressSelection]")
{
	// As above, but the IPv6 candidate that never answered was sent last because it is demoted: it loses by construction and is not demoted again.
	FRaceCandidate Demoted = V6(1);
	Demoted.bDemoted = true;
	FAddressRace Race({ V6(0), Demoted, V4(2) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	// The demoted candidate goes out last.
	CHECK(Race.Tick(0.060).SendInitialPacketTo == TArray<int32>({ 1 }));
	Race.OnAnswer(2, 0.070);
	REQUIRE(Race.Tick(0.070).Winner == TOptional<int32>(2));
	Race.OnAnswer(0, 0.090);
	FRaceEvents End = Race.Tick(0.271);
	CHECK(End.bGracePeriodOver);
	CHECK(End.SendInitialPacketTo.IsEmpty());
	CHECK(End.Demote.IsEmpty());
}

TEST_CASE("Net::AddressSelection::Race::TheFirstAnswerReportedWinsWhateverItsHandshakeTime", "[Net][AddressSelection]")
{
	// IPv6 is the faster path, yet both attempts were answered in one server tick, so both challenges arrive together and the later-sent IPv4
	// attempt's handshake time reads shorter by the stagger. The owner reports same-tick answers in attempt order (ReceiveFromCandidates), and
	// the race takes the first reported rather than the shorter measured time, which would pick the slower path.
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	(void)Race.Tick(0.030);
	Race.OnAnswer(0, 0.070);
	Race.OnAnswer(1, 0.070);
	REQUIRE(Race.Tick(0.070).Winner == TOptional<int32>(0));
	CHECK(Race.GetHandshakeRttSeconds(1).GetValue() < Race.GetHandshakeRttSeconds(0).GetValue());
}

TEST_CASE("Net::AddressSelection::Race::AttemptsDoNotBunchAfterALongFrame", "[Net][AddressSelection]")
{
	// A long frame leaves several attempts due at once; they still go out one per tick and a stagger apart, measured or not, so same-tick answers
	// stay rare.
	FAddressRace Handshake({ V4(0), V4(1), V4(2) }, EAddressFamily::IPv4, DefaultConfig());
	CHECK(Handshake.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Handshake.Tick(1.0).SendInitialPacketTo == TArray<int32>({ 1 }));
	CHECK(Handshake.Tick(1.0).SendInitialPacketTo.IsEmpty());
	CHECK(Handshake.Tick(1.031).SendInitialPacketTo == TArray<int32>({ 2 }));

	FAddressRace Table({ V4T(0, 0.040), V4T(1, 0.041), V4T(2, 0.042) }, EAddressFamily::IPv4, DefaultConfig());
	CHECK(Table.Tick(0.0).SendInitialPacketTo == TArray<int32>({ 0 }));
	CHECK(Table.Tick(1.0).SendInitialPacketTo == TArray<int32>({ 1 }));
	CHECK(Table.Tick(1.0).SendInitialPacketTo.IsEmpty());
	CHECK(Table.Tick(1.031).SendInitialPacketTo == TArray<int32>({ 2 }));
}

TEST_CASE("Net::AddressSelection::Race::AnAnswerFromAnUnsentOrAnsweredCandidateChangesNothing", "[Net][AddressSelection]")
{
	// A datagram can land on a candidate's socket before its initial packet went out, or twice from one candidate; neither is an answer.
	FAddressRace Race({ V6(0), V4(1) }, EAddressFamily::IPv6, DefaultConfig());
	(void)Race.Tick(0.0);
	Race.OnAnswer(1, 0.010);
	CHECK_FALSE(Race.HasAnswered(1));
	CHECK_FALSE(Race.Tick(0.010).Winner.IsSet());
	Race.OnAnswer(0, 0.020);
	Race.OnAnswer(0, 0.025);
	REQUIRE(Race.Tick(0.025).Winner == TOptional<int32>(0));
	CHECK(Race.GetHandshakeRttSeconds(0) == TOptional<double>(0.020));
}
