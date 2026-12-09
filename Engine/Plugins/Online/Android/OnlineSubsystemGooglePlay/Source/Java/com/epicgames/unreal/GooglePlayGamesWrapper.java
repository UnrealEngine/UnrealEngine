// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

package com.epicgames.unreal;

import android.app.Activity;
import android.content.Context;
import android.os.Handler;
import android.os.Looper;

import androidx.annotation.NonNull;

import com.google.android.gms.common.api.ApiException;
import com.google.android.gms.games.AchievementsClient;
import com.google.android.gms.games.GamesSignInClient;
import com.google.android.gms.games.LeaderboardsClient;
import com.google.android.gms.games.achievement.Achievement;
import com.google.android.gms.games.achievement.AchievementBuffer;
import com.google.android.gms.games.event.Event;
import com.google.android.gms.games.event.EventBuffer;
import com.google.android.gms.games.leaderboard.LeaderboardScore;
import com.google.android.gms.games.leaderboard.LeaderboardVariant;
import com.google.android.gms.games.playergameevent.PlayerGameEvent;
import com.google.android.gms.games.PlayGames;
import com.google.android.gms.games.PlayGamesSdk;
import com.google.android.gms.games.Player;
import com.google.android.gms.tasks.Task;
import com.google.android.gms.tasks.Tasks;

import java.util.ArrayList;
import java.util.List;

public class GooglePlayGamesWrapper
{
	public static Logger Log = new Logger("UE", "GooglePlayGamesWrapper");

	private static boolean bInitialized = false;

	private static class AuthCodeSettings
	{
		public AuthCodeSettings(String InServerClientId, boolean InForceRefreshToken)
		{
			ServerClientId = InServerClientId;
			ForceRefreshToken = InForceRefreshToken;
		}

		public String ServerClientId;
		public boolean ForceRefreshToken;
	}

	// This method should be called from the onCreate method on the Application.
	// synchronized: onCreate (main thread) and the JNI entry points (online async thread, via EnsureInitialized)
	// both reach bInitialized; the class monitor gives them a happens-before edge and makes the check-then-init atomic.
	static public synchronized void Initialize(Context AppContext)
	{
		Log.debug("Initializing");
		PlayGamesSdk.initialize(AppContext);
		bInitialized = true;
	}

	// Titles that disable the onCreate auto-init (AndroidRuntimeSettings::bAutoInitGooglePlayGamesAtStartup)
	// call Login on demand; make sure the SDK is initialized first so the sign-in client is usable.
	static public synchronized void EnsureInitialized(Context AppContext)
	{
		if (!bInitialized)
		{
			Initialize(AppContext);
		}
	}

	// PlayGamesSdk.initialize() is asynchronous with no completion callback, so on a deferred cold init
	// (bAutoInitGooglePlayGamesAtStartup=false) the first isAuthenticated() could in principle fire before the
	// GMS service bind settles. This short retry is defensive against that bind timing only. Note it is NOT a
	// remedy for a status 10 DEVELOPER_ERROR from a late init: the v2 SDK requires initialize() to run at app
	// startup (Application.onCreate / PlayGamesInitProvider) so its automatic sign-in is the in-flight attempt
	// isAuthenticated() awaits. Initializing on demand and immediately querying has no sign-in in progress and
	// is rejected locally -- the durable fix is to call Initialize() from GameApplication.onCreate (which the
	// title now does, gated by MarketSource and the login flag), not to lengthen this retry.
	private static final int SignInRetryDelayMs = 250;
	private static final int MaxSignInAttempts = 3; // initial attempt + up to 2 retries ~= 0.5s total

	// Login method to be accessed through JNI
	public static void Login(long TaskPtr, final Activity Activity, String InServerClientId, boolean InForceRefreshToken)
	{
		Log.debug("Login started");
		EnsureInitialized(Activity.getApplicationContext());
		AttemptSignIn(TaskPtr, Activity, InServerClientId, InForceRefreshToken, 0);
	}

	private static void AttemptSignIn(long TaskPtr, final Activity Activity, String InServerClientId, boolean InForceRefreshToken, int Attempt)
	{
		GamesSignInClient SignInClient = PlayGames.getGamesSignInClient(Activity);

		SignInClient.isAuthenticated().addOnCompleteListener(isAuthenticatedTask ->
			{
				if (isAuthenticatedTask.isSuccessful())
				{
					// Only request a server auth code when a server client id is actually configured; an unset
					// PlayGamesClientId arrives as an empty (non-null) string, and requesting with it just fails.
					final AuthCodeSettings AuthCodeData = (InServerClientId != null && !InServerClientId.isEmpty()) ? new AuthCodeSettings(InServerClientId, InForceRefreshToken) : null;
					if (isAuthenticatedTask.getResult().isAuthenticated())
					{
						Log.debug("User already authenticated. Requesting player data");
						RequestIdentityData(TaskPtr, Activity, AuthCodeData);
					}
					else
					{
						Log.debug("User not yet authenticated. Attempting sign in");
						SignInClient.signIn().addOnCompleteListener(SignInTask ->
							{
								if (SignInTask.isSuccessful())
								{
									if (SignInTask.getResult().isAuthenticated())
									{
										Log.debug("Sign in succeeded. Requesting player data");
										RequestIdentityData(TaskPtr, Activity, AuthCodeData);
									}
									else
									{
										LoginFailed(TaskPtr, "Sign in failed");
									}
								}
								else
								{
									LoginFailed(TaskPtr, "GamesSignInClient.signIn task failed. Maybe service was interrupted or wrong configuration?");
								}
							});
					}
				}
				else if (Attempt + 1 < MaxSignInAttempts)
				{
					// Surface the real GMS status code the failure path would otherwise swallow.
					Exception AuthEx = isAuthenticatedTask.getException();
					int StatusCode = (AuthEx instanceof ApiException) ? ((ApiException) AuthEx).getStatusCode() : -1;
					Log.debug("isAuthenticated not ready (attempt " + Attempt + ", status=" + StatusCode + ", ex=" + AuthEx + "); retrying");
					new Handler(Looper.getMainLooper()).postDelayed(
						() -> AttemptSignIn(TaskPtr, Activity, InServerClientId, InForceRefreshToken, Attempt + 1),
						SignInRetryDelayMs);
				}
				else
				{
					Exception AuthEx = isAuthenticatedTask.getException();
					int StatusCode = (AuthEx instanceof ApiException) ? ((ApiException) AuthEx).getStatusCode() : -1;
					LoginFailed(TaskPtr, "GamesSignInClient.isAuthenticated task failed after " + MaxSignInAttempts + " attempts (status=" + StatusCode + ", ex=" + AuthEx + ").");
				}
			});
	}

	private static Task<String> TryRequestAuthCode(Activity Activity, AuthCodeSettings Settings)
	{
		if (Settings == null)
		{
			return null;
		}
		Log.debug("Will request auth code");

		GamesSignInClient SignInClient = PlayGames.getGamesSignInClient(Activity);
		return SignInClient.requestServerSideAccess(Settings.ServerClientId, Settings.ForceRefreshToken);
	}

	private static void RequestIdentityData(long TaskPtr, Activity Activity, AuthCodeSettings Settings)
	{
		List<Task<?>> LoginTasks = new ArrayList<>();

		final Task<Player> GetPlayerTask = PlayGames.getPlayersClient(Activity).getCurrentPlayer();
		LoginTasks.add(GetPlayerTask);

		final Task<String> GetAuthCodeTask = TryRequestAuthCode(Activity, Settings);
		if (GetAuthCodeTask != null)
		{
			LoginTasks.add(GetAuthCodeTask);
		}

		Tasks.whenAllComplete(LoginTasks).addOnCompleteListener(CompositeTask ->
			{
				// Task returned by whenAllComplete always succeed
				if (GetPlayerTask.isSuccessful())
				{
					Player CurrentPlayer = GetPlayerTask.getResult();
					String AuthCode = null;
					if (GetAuthCodeTask != null)
					{
						if (GetAuthCodeTask.isSuccessful())
						{
							AuthCode = GetAuthCodeTask.getResult();
						}
						else
						{
							Log.warn("Could not get auth code. Maybe service was interrupted or wrong configuration?");
						}
					}
					LoginSuccess(TaskPtr, CurrentPlayer, AuthCode);
				}
				else
				{
					LoginFailed(TaskPtr, "PlayersClient.getCurrentPlayer task failed. Maybe service was interrupted or wrong configuration?");
				}
			});
	}

	static void LoginSuccess(long TaskPtr, @NonNull Player Player, String AuthCode)
	{
		Log.debug("Login succeeded");
		nativeLoginSuccess(TaskPtr, Player.getPlayerId(), Player.getDisplayName(), AuthCode);
	}

	static void LoginFailed(long TaskPtr, @NonNull String ErrorMessage)
	{
		Log.warn(ErrorMessage);
		nativeLoginFailed(TaskPtr);
	}

	// Fire-and-forget: increments a Play Games event counter. Requires the player to be signed in.
	public static void IncrementEvent(Activity Activity, String EventId, int IncrementAmount)
	{
		Log.debug("IncrementEvent " + EventId + " by " + IncrementAmount);
		EnsureInitialized(Activity.getApplicationContext());
		PlayGames.getEventsClient(Activity).increment(EventId, IncrementAmount);
	}

	// Reads back the local player's event counters. Marshals the buffer as parallel arrays to a single native call.
	public static void QueryEvents(long TaskPtr, Activity Activity)
	{
		EnsureInitialized(Activity.getApplicationContext());
		PlayGames.getEventsClient(Activity)
			.load(false)
			.addOnCompleteListener(LoadEventsTask ->
			{
				if (LoadEventsTask.isSuccessful())
				{
					Log.debug("Events data received");

					EventBuffer Events = LoadEventsTask.getResult().get();
					int Count = Events.getCount();

					String[] EventIds = new String[Count];
					String[] Names = new String[Count];
					String[] Descriptions = new String[Count];
					long[] Values = new long[Count];
					String[] FormattedValues = new String[Count];
					boolean[] IsVisible = new boolean[Count];

					for (int Idx = 0; Idx < Count; Idx++)
					{
						Event Current = Events.get(Idx);

						EventIds[Idx] = Current.getEventId();
						Names[Idx] = Current.getName();
						Descriptions[Idx] = Current.getDescription();
						Values[Idx] = Current.getValue();
						FormattedValues[Idx] = Current.getFormattedValue();
						IsVisible[Idx] = Current.isVisible();
					}

					Events.release();

					nativeQueryEventsSuccess(TaskPtr, EventIds, Names, Descriptions, Values, FormattedValues, IsVisible);
				}
				else
				{
					Log.warn("Failed to get events data: " + LoadEventsTask.getException().getMessage());
					nativeQueryEventsFailed(TaskPtr);
				}
			});
	}

	// Game Stats property value type tags. Must stay in sync with EGameStatsPropType in OnlineGameStatsInterfaceGooglePlay.cpp.
	static final int GAMESTATS_PROP_STRING = 0;
	static final int GAMESTATS_PROP_LONG = 1;
	static final int GAMESTATS_PROP_DOUBLE = 2;
	static final int GAMESTATS_PROP_BOOL = 3;

	// Buffers a Game Stats event with typed properties. Values arrive stringified with a parallel type tag so we can
	// call the matching PlayerGameEvent.Builder.addProperty overload; property names/types must match the console schema.
	public static void RecordGameStatsEvent(Activity Activity, String EventName, String[] Keys, int[] Types, String[] Values)
	{
		EnsureInitialized(Activity.getApplicationContext());
		PlayerGameEvent.Builder Builder = new PlayerGameEvent.Builder(EventName);
		for (int Idx = 0; Idx < Keys.length; Idx++)
		{
			try
			{
				switch (Types[Idx])
				{
					case GAMESTATS_PROP_LONG:
						Builder.addProperty(Keys[Idx], Long.parseLong(Values[Idx]));
						break;
					case GAMESTATS_PROP_DOUBLE:
						Builder.addProperty(Keys[Idx], Double.parseDouble(Values[Idx]));
						break;
					case GAMESTATS_PROP_BOOL:
						Builder.addProperty(Keys[Idx], Boolean.parseBoolean(Values[Idx]));
						break;
					default:
						Builder.addProperty(Keys[Idx], Values[Idx]);
						break;
				}
			}
			catch (NumberFormatException Ex)
			{
				// A UInt64 above Long.MAX_VALUE (or any malformed numeric) stringifies fine C++-side but throws here;
				// drop just this property so one bad value can't abort the loop and the recordEvent call.
				Log.warn("RecordGameStatsEvent: dropping property '" + Keys[Idx] + "' with unparseable value '" + Values[Idx] + "'");
			}
		}
		PlayGames.getGameStatsClient(Activity).recordEvent(Builder.build());
	}

	// Flushes buffered Game Stats events to Play Games.
	public static void RequestGameStatsUpload(Activity Activity)
	{
		EnsureInitialized(Activity.getApplicationContext());
		PlayGames.getGameStatsClient(Activity).requestEventsUpload();
	}

	public static void RequestPlayerLeaderboardScore(long TaskPtr, Activity Activity, String LeaderboardId)
	{
		EnsureInitialized(Activity.getApplicationContext());
		PlayGames.getLeaderboardsClient(Activity).loadCurrentPlayerLeaderboardScore(LeaderboardId, LeaderboardVariant.TIME_SPAN_ALL_TIME,  LeaderboardVariant.COLLECTION_PUBLIC)
			.addOnCompleteListener(LoadScoreTask ->
			{
				if (LoadScoreTask.isSuccessful())
				{
					Log.debug("Score received for leaderboard" + LeaderboardId);
					LeaderboardScore Result = LoadScoreTask.getResult().get();

					if (Result == null)
					{
						Log.warn("Player not yet in the leaderboard " + LeaderboardId);
					}
					else
					{
						nativeLeaderboardRequestSuccess(TaskPtr,
								Result.getScoreHolder().getDisplayName(),
								Result.getScoreHolder().getPlayerId(),
								Result.getRank(),
								Result.getRawScore());
						return;
					}
				}
				nativeLeaderboardRequestFailed(TaskPtr);
			}); 
	}

	public static void SubmitLeaderboardsScores(long TaskPtr, Activity Activity, String[] Leaderboards, long[] NewScores)
	{
		EnsureInitialized(Activity.getApplicationContext());
		if (Leaderboards.length != NewScores.length)
		{
			Log.warn("Missmatch in leaderboards/scores array sizes");
		}

		LeaderboardsClient Client = PlayGames.getLeaderboardsClient(Activity); 
		int Count = Math.min(Leaderboards.length, NewScores.length);
		List<Task<?>> UpdateLeaderboardTasks = new ArrayList<>();

		for( int Idx = 0; Idx < Count; Idx ++)
		{
			UpdateLeaderboardTasks.add(Client.submitScoreImmediate(Leaderboards[Idx], NewScores[Idx]));
		}

		Tasks.whenAllComplete(UpdateLeaderboardTasks).addOnCompleteListener(CompositeTask ->
			{
				Log.debug("Submit leaderboards scores response received");

				List<Task<?>> Tasks = CompositeTask.getResult();
				boolean bSuccess = true;
				for (int Idx = 0; Idx < Count; Idx ++)
				{
					Task<?> Task = Tasks.get(Idx);
					if (!Task.isSuccessful())
					{
						bSuccess = false;
						Log.warn("Failed to update leaderboard " + Leaderboards[Idx] + ":" + Task.getException().getMessage());
					}
				}

				nativeFlushLeaderboardsCompleted(TaskPtr, bSuccess);
			});
	}

	public static void ShowLeaderboardUI(Activity Activity, String LeaderboardId)
	{
		EnsureInitialized(Activity.getApplicationContext());
		PlayGames.getLeaderboardsClient(Activity)
			.getLeaderboardIntent(LeaderboardId)
			.addOnSuccessListener(Intent -> Activity.startActivityForResult(Intent, GameActivity.REQUEST_CODE_SHOW_GOOGLEPLAY_UI));
	}

	public static void QueryAchievements(long TaskPtr, Activity Activity)
	{
		EnsureInitialized(Activity.getApplicationContext());
		PlayGames.getAchievementsClient(Activity)
			.load(false)
			.addOnCompleteListener(LoadAchievementsTask ->
			{
				if (LoadAchievementsTask.isSuccessful())
				{
					Log.debug("Achievements data received");

					AchievementBuffer Achievements = LoadAchievementsTask.getResult().get();
					int Count = Achievements.getCount();

					String[] AchievementIds = new String[Count];
					int[] Types = new int[Count];
					int[] Steps = new int[Count];
					int[] TotalSteps = new int[Count];
					String[] Titles = new String[Count];
					String[] Descriptions = new String[Count];
					boolean[] IsHidden = new boolean[Count];
					long[] LastUpdatedTimestamps = new long[Count];

					for (int Idx = 0; Idx < Count; Idx++)
					{
						Achievement Current = Achievements.get(Idx);

						AchievementIds[Idx] = Current.getAchievementId(); 
						Types[Idx] = Current.getType();
						Titles[Idx] = Current.getName();
						Descriptions[Idx] = Current.getDescription();
						IsHidden[Idx] = Current.getState() == Achievement.STATE_HIDDEN;
						LastUpdatedTimestamps[Idx] = Current.getLastUpdatedTimestamp();

						if (Current.getType() == Achievement.TYPE_INCREMENTAL)
						{
							Steps[Idx] = Current.getCurrentSteps();
							TotalSteps[Idx] = Current.getTotalSteps();
						}
						else //Achievement.TYPE_STANDARD
						{
							TotalSteps[Idx] = 0;
							if (Current.getState() == Achievement.STATE_UNLOCKED)
							{
								Steps[Idx] = 1;
							}
							else
							{
								Steps[Idx] = 0;
							}
						}
					}

					nativeQueryAchievementsSuccess(TaskPtr, AchievementIds, Types, Steps, TotalSteps, Titles, Descriptions, IsHidden, LastUpdatedTimestamps);
				}
				else
				{
					Log.warn("Failed to get achievements data: " + LoadAchievementsTask.getException().getMessage());
					nativeQueryAchievementsFailed(TaskPtr);
				}
			});
	}

	static final int WRITE_ACHIEVEMENT_ACTION_UNLOCK = 0;
	static final int WRITE_ACHIEVEMENT_ACTION_WRITE_STEPS = 1;
	
	public static void WriteAchievements(long TaskPtr, Activity Activity, String[] AchievementIds, int[] Actions, int[] Values)
	{
		EnsureInitialized(Activity.getApplicationContext());
		if (AchievementIds.length != Actions.length || AchievementIds.length != Values.length)
		{
			Log.warn("Missmatch in leaderboards/scores array sizes");
		}

		AchievementsClient Client = PlayGames.getAchievementsClient(Activity);
		List<Task<?>> WriteTasks = new ArrayList<>();

		int Count = Math.min(Math.min(AchievementIds.length, Actions.length), Values.length);
		for (int Idx = 0; Idx < Count; Idx ++)
		{
			switch ( Actions[Idx] )
			{
				case WRITE_ACHIEVEMENT_ACTION_UNLOCK:
				{
					WriteTasks.add(Client.unlockImmediate(AchievementIds[Idx]));
				}
				break;
				case WRITE_ACHIEVEMENT_ACTION_WRITE_STEPS:
				{
					WriteTasks.add(Client.setStepsImmediate(AchievementIds[Idx], Values[Idx]));
				}
				break;
			}
		}
		Tasks.whenAllComplete(WriteTasks).addOnCompleteListener(CompositeTask ->
			{
				Log.debug("Write achievements response received");

				List<Task<?>> Tasks = CompositeTask.getResult();
				List<String> Succeeded = new ArrayList<>();
				for (int Idx = 0; Idx < Count; Idx ++)
				{
					Task<?> Task = Tasks.get(Idx);
					if (Task.isSuccessful())
					{
						Succeeded.add(AchievementIds[Idx]);
					}
					else
					{
						Log.warn("Failed to write achievement" + AchievementIds[Idx] + ":" + Task.getException().getMessage());
					}
				}
				nativeWriteAchievementsCompleted(TaskPtr, Succeeded.toArray(new String[0]));
			});
	}

	public static void ShowAchievementsUI(Activity Activity)
	{
		EnsureInitialized(Activity.getApplicationContext());
		PlayGames.getAchievementsClient(Activity)
			.getAchievementsIntent()
			.addOnSuccessListener(Intent -> Activity.startActivityForResult(Intent, GameActivity.REQUEST_CODE_SHOW_GOOGLEPLAY_UI));
	}

	native static void nativeLoginSuccess(long TaskPtr, String PlayerId, String DisplayName, String AuthCode);
	native static void nativeLoginFailed(long TaskPtr);

	native static void nativeLeaderboardRequestSuccess(long TaskPtr, String DisplayName, String PlayerId, long Rank, long RawScore);
	native static void nativeLeaderboardRequestFailed(long TaskPtr);
	native static void nativeFlushLeaderboardsCompleted(long TaskPtr, boolean Success);

	native static void nativeQueryAchievementsSuccess(long TaskPtr, String[] AchievementIds, int[] Types, int[] Steps, int[] TotalSteps, String[] Titles, String[] Descriptions, boolean[] IsHidden, long[] LastUpdatedTimestamps);
	native static void nativeQueryAchievementsFailed(long TaskPtr);

	native static void nativeQueryEventsSuccess(long TaskPtr, String[] EventIds, String[] Names, String[] Descriptions, long[] Values, String[] FormattedValues, boolean[] IsVisible);
	native static void nativeQueryEventsFailed(long TaskPtr);

	native static void nativeWriteAchievementsCompleted(long TaskPtrr, String[] Succeeded);
}
