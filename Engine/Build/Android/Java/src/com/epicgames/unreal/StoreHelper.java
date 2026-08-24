//This file needs to be here so the "ant" build step doesnt fail when looking for a /src folder.

package com.epicgames.unreal;

import android.content.Intent;
import android.os.Bundle;

public interface StoreHelper
{
	public boolean QueryInAppPurchases(String[] ProductIDs);
	public boolean BeginPurchase(String[] ProductIDs, String ObfuscatedAccountId);
	public boolean IsAllowedToMakePurchases();
	public void AcknowledgePurchase(String purchaseToken);
	public void ConsumePurchase(String purchaseToken);
	public boolean QueryExistingPurchases();
	public String GetBillingCountryCode();
	public boolean GetIsAlternativeBillingOnlyAvailable();
	public boolean ShowAlternativeBillingOnlyInformationDialog();
	public void RequestStoreReview();
	public void	onDestroy();

	// Billing program support. Defaulted so store helpers that predate the Billing Choice program
	// (and the non-GooglePlay channel stubs) keep compiling and simply report "no program active".
	// These ordinals are the JNI wire format and must stay in step with EAndroidBillingProgram in
	// Engine/Source/Runtime/Core/Public/Android/AndroidPlatformMisc.h (GpbOnly / AltBillingReporting /
	// BillingChoice). Java enums don't cross JNI cleanly, so we transmit raw int ordinals.
	// This is the only copy - implementors inherit these rather than redeclaring them.
	public static final int BILLING_PROGRAM_MODE_GPB_ONLY = 0;
	public static final int BILLING_PROGRAM_MODE_ALT_BILLING_REPORTING = 1;
	public static final int BILLING_PROGRAM_MODE_BILLING_CHOICE = 2;

	default void SetBillingProgram(int BillingProgramMode) {}
	default int GetBillingProgramMode() { return BILLING_PROGRAM_MODE_GPB_ONLY; }
	default boolean GetIsBillingChoiceAvailable() { return false; }
	default boolean RequestExternalTransactionToken() { return false; }
	// LanguageTag is an IETF BCP 47 tag for the language the game is displaying, or "" for "no opinion"
	// (which leaves Play to fall back to the device locale).
	default boolean RequestBillingChoiceInfo(String LanguageTag) { return false; }
	default boolean ShowBillingProgramInformationDialog(String ExternalTransactionToken) { return false; }
}