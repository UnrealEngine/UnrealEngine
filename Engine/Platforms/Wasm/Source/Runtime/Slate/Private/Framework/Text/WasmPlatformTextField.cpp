// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/Text/WasmPlatformTextField.h"
#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/TextLayout.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ConfigCacheIni.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Input/IVirtualKeyboardEntry.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include <atomic>
#include <pthread.h>
#include <stdlib.h>
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>

DEFINE_LOG_CATEGORY_STATIC(LogWasmTextField, Log, All);

namespace UE::Wasm::TextField
{
	/** The page field's kind, which picks the keyboard's layout. The page has the same numbers */
	enum class EKind : int32 { Text, Number, Url, Email, Password };

	namespace
	{
		// Game thread only
		TWeakPtr<IVirtualKeyboardEntry> GEntry;
		/** Counts the text boxes shown, so text the page sent for an earlier one is dropped */
		int32 GSession = 0;
		/** The text the page field and the text box last agreed on: what the last show gave the field, or what the field
		 *  last sent */
		FString GPageText;
		/** GPageText before the frame the field last sent text in (GPageTextFrame). The text box may still have this: it
		 *  takes a frame's updates in at its next tick */
		FString GPreviousPageText;
		uint64 GPageTextFrame = 0;
		/** The frame of the field's latest update, a selection alone too (GFrameCounter) */
		uint64 GPageUpdateFrame = 0;
		/** The text box's text at its last show, or after Enter's commit since. A Text bound to a commit-only value still
		 *  reads this while the field is edited */
		FString GEntryTextAtShow;
		/** Enter was pressed in a one-line field since the last show: the commit may have changed the text box's text (a
		 *  chat box empties itself) */
		bool GIsCommittedSinceShow = false;
		/** The field has sent text since that Enter (the frame does not say: both can come in one) */
		bool GHasFieldSentTextSinceCommit = false;
		/** The text box's text has differed from GEntryTextAtShow since the last show (it follows the field): one that
		 *  reads GEntryTextAtShow again was set back by the game (a clear button) */
		bool GHasEntryFollowedField = false;
		/** The selection the page field and the text box last agreed on (UTF-16 offsets into the text, as the page's). From
		 *  the field, the start is after the end for a selection whose caret is at its end (FSlateEditableTextLayout::Tick
		 *  puts the caret at the beginning of one given in order) */
		int32 GSelectionStart = INDEX_NONE;
		int32 GSelectionEnd = INDEX_NONE;
		/** The field's updates taken in this session. The field counts those it sent, and takes the text box's caret only
		 *  when the text box had them all */
		int32 GPageUpdatesApplied = 0;
		/** The page says its field has the focus (WasmTextField_PageFocus). Only then are the keys the field's
		 *  (FWasmPlatformApplicationMisc::SetPageTextField): one pressed before the show reaches the page, or after the
		 *  browser took the focus, is the text box's */
		bool GIsPageFieldFocused = false;
		/** The session of the show ApplyPageFocus made to give the field the text box's own edits; not checked again */
		int32 GResyncSession = INDEX_NONE;
		/** The kind (EKind) the field was last shown with */
		int32 GShownKind = INDEX_NONE;
		/** Written by the game thread at each show, read by the main thread when the page sends text */
		std::atomic<pthread_t> GGameThread{};

		struct FShowRequest
		{
			int32 Session = 0;
			EKind Kind = EKind::Text;
			bool bMultiline = false;
			bool bAutocorrect = false;
			/** The field keeps its text and caret: a show for the text box that already has the keyboard */
			bool bKeepText = false;
			/** With bKeepText: the field takes the selection given all the same */
			bool bTakeSelection = false;
			int32 RevealDelayMs = 0;
			int32 FadeInMs = 0;
			int32 SelectionStart = 0;
			int32 SelectionEnd = 0;
			/** The caret is at the selection's beginning */
			bool bSelectionBackward = false;
			TArray<ANSICHAR> Utf8Text;
		};

		/** The text bar's timing, UWasmTargetSettings' KeyboardTextBarRevealDelayMs and KeyboardTextBarFadeInMs (the defaults
		 *  here are that class's and BaseWasmEngine.ini's) */
		struct FBarTiming
		{
			int32 RevealDelayMs = 150;
			int32 FadeInMs = 100;
		};

		const FBarTiming& GetBarTiming()
		{
			static const FBarTiming Timing = []()
			{
				constexpr int32 MaxMs = 1000;
				const TCHAR* Section = TEXT("/Script/WasmTargetPlatform.WasmTargetSettings");
				FBarTiming Read;
				if (GConfig)
				{
					GConfig->GetInt(Section, TEXT("KeyboardTextBarRevealDelayMs"), Read.RevealDelayMs, GEngineIni);
					GConfig->GetInt(Section, TEXT("KeyboardTextBarFadeInMs"), Read.FadeInMs, GEngineIni);
				}
				Read.RevealDelayMs = FMath::Clamp(Read.RevealDelayMs, 0, MaxMs);
				Read.FadeInMs = FMath::Clamp(Read.FadeInMs, 0, MaxMs);
				UE_LOGF(LogWasmTextField, Display, "Wasm text field: the text bar waits %d ms and fades in over %d ms", Read.RevealDelayMs, Read.FadeInMs);
				return Read;
			}();
			return Timing;
		}

		/** An update from the page field: its selection, with its whole text when that changed too */
		struct FPageUpdate
		{
			int32 Session = 0;
			bool bHasText = false;
			FString Text;
			int32 SelectionStart = 0;
			int32 SelectionEnd = 0;
		};

		struct FPageFocus
		{
			int32 Session = 0;
			bool bFocused = false;
		};

		struct FPageSelection
		{
			int32 Session = 0;
			int32 Updates = 0;
			int32 Start = 0;
			int32 End = 0;
			bool bBackward = false;
		};

		EKind KindOf(EKeyboardType Type)
		{
			switch (Type)
			{
			// The decimal keypad, as native iOS (UIKeyboardTypeDecimalPad): it has no minus key on a phone in Safari, and no
			// browser keypad has one
			case EKeyboardType::Keyboard_Number: return EKind::Number;
			case EKeyboardType::Keyboard_Web: return EKind::Url;
			case EKeyboardType::Keyboard_Email: return EKind::Email;
			case EKeyboardType::Keyboard_Password: return EKind::Password;
			default: return EKind::Text;
			}
		}

		/** A text box's text as the page field holds it */
		FString GetEntryText(const IVirtualKeyboardEntry& Entry)
		{
			FString Text = Entry.GetText().ToString();
			if (Entry.IsMultilineEntry())
			{
				// The page field's lines end with a line feed alone, and its offsets count that one character
				Text.ReplaceInline(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
				Text.ReplaceCharInline(TEXT('\r'), TEXT('\n'), ESearchCase::CaseSensitive);
			}
			return Text;
		}

		/** Whether the field's text stands for the text box that has the keyboard (its text is Text). The text box can be
		 *  one update behind: it takes the field's text at its next tick, and a bound Text follows only once the game has
		 *  handled that tick's OnTextChanged */
		bool IsFieldTextCurrent(const FString& Text)
		{
			// Not after Enter: a text box that emptied itself in the commit (a chat box) reads as the text from before the
			// last update. Only until the field sends text again: a show does not always follow Enter
			const bool bCommittedSinceText = GIsCommittedSinceShow && !GHasFieldSentTextSinceCommit;
			const bool bOneUpdateBehind = !bCommittedSinceText && Text == GPreviousPageText && GFrameCounter <= GPageTextFrame + 1;
			// A Text bound to a commit-only value does not follow the field at all
			const bool bUnchangedSinceShow = Text == GEntryTextAtShow && !bCommittedSinceText && !GHasEntryFollowedField;
			return Text == GPageText || bOneUpdateBehind || bUnchangedSinceShow;
		}

		/** Game thread, in order with the key events: the page field took or lost the focus */
		void ApplyPageFocus(int32 Session, bool bFocused)
		{
			const TSharedPtr<IVirtualKeyboardEntry> Entry = GEntry.Pin();
			if (Session != GSession || !Entry.IsValid())
			{
				return;
			}
			const bool bWasFocused = GIsPageFieldFocused;
			GIsPageFieldFocused = bFocused;
			FPlatformApplicationMisc::SetPageTextField(!bFocused ? EWasmPageTextField::None
				: Entry->IsMultilineEntry() ? EWasmPageTextField::MultiLine : EWasmPageTextField::SingleLine);
			// A text box reads its password attribute once a frame: a show in the frame of the change (Enter's key up in the
			// frame of its key down) had the kind from before
			if (bFocused && int32(KindOf(Entry->GetVirtualKeyboardType())) != GShownKind)
			{
				FSlateApplication::Get().ShowVirtualKeyboard(true, 0, Entry);
				return;
			}
			// Keys that came while the field had no focus edited the text box: the field takes that text in a show of its
			// own (once until the field next sends text, or a text box whose text is never the field's would ask each time)
			if (bFocused && !bWasFocused && GSession != GResyncSession && !IsFieldTextCurrent(GetEntryText(*Entry)))
			{
				FSlateApplication::Get().ShowVirtualKeyboard(true, 0, Entry);
				GResyncSession = GSession;
			}
		}

		void NoteEntryText(const IVirtualKeyboardEntry& Entry)
		{
			GHasEntryFollowedField = GHasEntryFollowedField || GetEntryText(Entry) != GEntryTextAtShow;
		}

		void ApplyPageUpdate(const FPageUpdate& Update)
		{
			const TSharedPtr<IVirtualKeyboardEntry> Entry = GEntry.Pin();
			if (Update.Session != GSession || !Entry.IsValid())
			{
				return;
			}
			++GPageUpdatesApplied;
			NoteEntryText(*Entry);
			if (Update.bHasText)
			{
				if (GPageTextFrame != GFrameCounter)
				{
					GPreviousPageText = GPageText;
					GPageTextFrame = GFrameCounter;
				}
				GPageText = Update.Text;
				GHasFieldSentTextSinceCommit = true;
				GResyncSession = INDEX_NONE;
			}
			// A selection goes with the text: the text box takes one only at a tick that takes a text
			// (FSlateEditableTextLayout::Tick), as from the native keyboards
			Entry->SetTextFromVirtualKeyboard(FText::FromString(GPageText), ETextEntryType::TextEntryUpdated);
			Entry->SetSelectionFromVirtualKeyboard(Update.SelectionStart, Update.SelectionEnd);
			GSelectionStart = Update.SelectionStart;
			GSelectionEnd = Update.SelectionEnd;
			GPageUpdateFrame = GFrameCounter;
		}

		/** Main thread: sends the field's update to the game thread in order with the key events: a key pressed before it
		 *  is the text box's before it */
		void PostPageUpdate(FPageUpdate* Update)
		{
			if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(), GGameThread.load(), [](void* Arg)
				{
					const TUniquePtr<FPageUpdate> Owned(static_cast<FPageUpdate*>(Arg));
					FPlatformApplicationMisc::QueueWithInput([Update = MoveTemp(*Owned)]() { ApplyPageUpdate(Update); });
				}, Update))
			{
				delete Update;
			}
		}
	}
}

/** Main thread: a caret or selection the player made in the text box becomes the page field's */
EM_JS(void, WasmTextField_SetSelection, (int Session, int Updates, int Start, int End, int Backward), {
	var State = typeof Module !== "undefined" ? Module["ueTextField"] : null;
	if (!State || !State.wanted || State.session !== Session || State.sent !== Updates || !State.element) { return; }
	State.sel = [Start, End, !!Backward];
	try { State.element.setSelectionRange(Start, End, Backward ? "backward" : "forward"); } catch (e) {}
});

namespace UE::Wasm::TextField
{
	namespace
	{
		/** A text box's selection as offsets into Text. A multi-line text box reports offsets within a line
		 *  (IVirtualKeyboardEntry::GetSelection), so its selection is read from the focused widget when that is Slate's
		 *  multi-line text; any other multi-line widget gives none, a derived class too (a widget says its own type's
		 *  name). bOutBackward: the caret is at the selection's beginning, which only the multi-line widget says */
		bool GetEntrySelection(IVirtualKeyboardEntry& Entry, const FString& Text, int32& OutStart, int32& OutEnd, bool& bOutBackward)
		{
			bOutBackward = false;
			if (!Entry.IsMultilineEntry())
			{
				int Start = 0;
				int End = 0;
				if (!Entry.GetSelection(Start, End))
				{
					return false;
				}
				OutStart = Start;
				OutEnd = End;
				return true;
			}
			static const FName MultiLineType("SMultiLineEditableText");
			const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
			if (!Focused.IsValid() || Focused->GetType() != MultiLineType)
			{
				return false;
			}
			const auto OffsetOf = [&Text](const FTextLocation& Location)
			{
				int32 LineStart = 0;
				for (int32 Line = 0; Line < Location.GetLineIndex() && LineStart != INDEX_NONE; ++Line)
				{
					const int32 Break = Text.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, LineStart);
					LineStart = Break == INDEX_NONE ? INDEX_NONE : Break + 1;
				}
				return LineStart == INDEX_NONE ? INDEX_NONE : LineStart + Location.GetOffset();
			};
			const TSharedPtr<SMultiLineEditableText> MultiLine = StaticCastSharedPtr<SMultiLineEditableText>(Focused);
			const FTextSelection Selection = MultiLine->GetSelection();
			OutStart = OffsetOf(Selection.GetBeginning());
			OutEnd = OffsetOf(Selection.GetEnd());
			bOutBackward = OutStart != OutEnd && MultiLine->GetCursorLocation() == Selection.GetBeginning();
			return OutStart != INDEX_NONE && OutEnd != INDEX_NONE;
		}

		/** Game thread (the text box's OnSelectionChanged, called whenever it lays out its caret): a caret or selection
		 *  the player made in the text box goes to the page field */
		void OnEntrySelectionChanged()
		{
			const TSharedPtr<IVirtualKeyboardEntry> Entry = GEntry.Pin();
			if (Entry.IsValid())
			{
				NoteEntryText(*Entry);
			}
			int32 Start = 0;
			int32 End = 0;
			bool bBackward = false;
			// The two ends are compared, not the direction: a one-line text box gives none, and by hand a direction
			// changes only with an end. A multi-line selection that game code turns around in place is not sent
			if (!Entry.IsValid() || !GetEntrySelection(*Entry, GPageText, Start, End, bBackward)
				|| (Start == FMath::Min(GSelectionStart, GSelectionEnd) && End == FMath::Max(GSelectionStart, GSelectionEnd)))
			{
				return;
			}
			// Taking in the field's update, the text box reports carets of its own making, not the player's
			if (GFrameCounter <= GPageUpdateFrame + 1)
			{
				return;
			}
			GSelectionStart = Start;
			GSelectionEnd = End;
			if (emscripten_is_main_runtime_thread())
			{
				WasmTextField_SetSelection(GSession, GPageUpdatesApplied, Start, End, bBackward ? 1 : 0);
				return;
			}
			FPageSelection* Selection = new FPageSelection{ GSession, GPageUpdatesApplied, Start, End, bBackward };
			if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(),
				[](void* Arg)
				{
					const TUniquePtr<FPageSelection> Owned(static_cast<FPageSelection*>(Arg));
					WasmTextField_SetSelection(Owned->Session, Owned->Updates, Owned->Start, Owned->End, Owned->bBackward ? 1 : 0);
				}, Selection))
			{
				delete Selection;
			}
		}
	}
}

/**
 * Main thread: focuses the page's field for a text box, with that box's text. An input (a single line), a password input (a
 * password box) and a textarea (several lines), made on the first call and kept; Module.ueTextField is their state.
 * - A field no text box is using is not rendered, and holds no text. The field of a text box whose keyboard is not up (a
 *   hardware keyboard, a keyboard the player closed) is 1 CSS pixel, transparent and fixed at the page's corner, with a 16px
 *   font: the browser neither scrolls to it nor zooms in on it (iOS zooms on a smaller font).
 * - While the keyboard is up (the visual viewport is shorter than the page) the field is a white bar across the bottom of the
 *   visual viewport, just above the keyboard, as the native Android keyboard's input field is (GameActivity's
 *   VirtualKeyboardInput): the keyboard can cover the text box itself, and the player sees and edits the text in the bar.
 * - The browser opens the keyboard only inside a user activation. A tap's touchstart gives none and Slate focuses the text box
 *   on it, so this call can come before the activation, and Safari wants the focus made inside the tap's own event: the
 *   touchend listener focuses the field again there, once, after a focus this call made with no keyboard up.
 * - A field that already has the focus is blurred first: focusing it again would be no change, and no keyboard.
 * - The field's caret and selection are the text box's, which draws them: the field's go to the text box with each change,
 *   and one the player makes in the text box (a tap, a drag) comes back through WasmTextField_SetSelection.
 * - The canvas keeps its CSS height while the keyboard is wanted. The keyboard changes the page's bottom safe-area inset and
 *   with it the canvas's box; the engine then sizes the canvas again, and a canvas given a new size is cleared, which flashed
 *   the game each time the keyboard opened and closed. The height is the page's again when the keyboard has closed, also
 *   while the text box keeps it (the next show, tap or keyboard holds it again), and once the keyboard is no longer
 *   wanted: at the first window resize, or after a second without one. At a resize that changes the window's width (a
 *   rotation) the canvas takes and keeps the new orientation's height.
 */
EM_JS(void, WasmTextField_Show, (int Session, double TextAddress, int KeepText, int Kind, int Multiline, int Autocorrect, int RevealDelayMs, int FadeInMs,
	int SelectionStart, int SelectionEnd, int SelectionBackward), {
	if (typeof document === "undefined" || typeof Module === "undefined" || !document.body) { return; }
	var State = Module["ueTextField"];
	if (!State) {
		State = Module["ueTextField"] = { session: 0, wanted: false, element: null };
		// Both styles say the field's text can be selected: a page that turns selection off for everything (user-select: none
		// on the body, as a game page does to stop long-press menus) hands that to the fields, and Safari opens no keyboard
		// for such a field
		// The hidden field does not wrap: at 1 pixel wide every character would be a line, and a hardware keyboard's Up and
		// Down would move by one character
		State.hiddenCss = "position:fixed;left:0;top:0;width:1px;height:1px;margin:0;padding:0;border:0;outline:0;opacity:0;font-size:16px;resize:none;pointer-events:none;-webkit-user-select:text;user-select:text;white-space:pre;overflow:hidden";
		// The space around the bar's text is a border, not padding: a multi-line field shows scrolled text in its padding
		State.barCss = "position:fixed;left:env(safe-area-inset-left);top:0;width:calc(100% - env(safe-area-inset-left) - env(safe-area-inset-right));height:auto;box-sizing:border-box;margin:0;padding:0 12px;border:solid #fff;border-width:8px 0;border-radius:0;outline:0;opacity:1;font:16px/1.3 system-ui,sans-serif;color:#000;background:#fff;resize:none;z-index:2147483647;pointer-events:auto;-webkit-user-select:text;user-select:text";
		// A field no text box is using is not rendered at all: it cannot take the focus or a touch, and assistive technology
		// does not list it (the native Android field leaves its layout when the keyboard hides)
		State.idleCss = "display:none";
		var Make = function(Tag, Id, Type) {
			var Element = document.createElement(Tag);
			Element.id = Id;
			if (Type) { Element.type = Type; }
			Element.tabIndex = -1;
			Element.autocomplete = "off";
			Element.spellcheck = false;
			Element.setAttribute("autocapitalize", "off");
			if (Tag === "textarea") { Element.rows = 2; }
			Element.style.cssText = State.idleCss;
			Element.addEventListener("input", function(Event) {
				if (!State.wanted || State.element !== Element) { return; }
				if (State.held) { State.noteHeld(Element.value, Element.selectionEnd, Event.data, Event.inputType); return; }
				State.sendInput(Element);
			});
			// Enter in a one-line field is the text box's commit, which may change its text (a chat box empties itself);
			// the text box shows the field again at Enter's key up. What is typed in between is held: sent at once it
			// would be part of the commit, or put the committed text back
			if (Tag !== "textarea") {
				Element.addEventListener("keydown", function(Event) {
					if (Event.key !== "Enter" || Event.repeat || Event.isComposing || Event.keyCode === 229 || !State.wanted || State.element !== Element) { return; }
					_WasmTextField_PageCommit(State.session);
					if (!State.held) {
						State.held = { value: Element.value, last: Element.value, marks: new Array(Element.value.length).fill(false), typed: "", down: true, waits: 0 };
						State.heldTimer = setTimeout(State.release, 1000);
					}
				});
				Element.addEventListener("keyup", function(Event) {
					if (Event.key === "Enter" && State.held) { State.held.down = false; }
				});
			}
			["focus", "blur"].forEach(function(Name) {
				Element.addEventListener(Name, function() {
					if (State.wanted && State.element === Element) { _WasmTextField_PageFocus(State.session, Name === "focus" ? 1 : 0); }
				});
			});
			// Not every browser sends the document's selectionchange for a field
			["select", "keyup", "click"].forEach(function(Name) { Element.addEventListener(Name, function() { State.sendSel(); }); });
			document.body.appendChild(Element);
			return Element;
		};
		// sel is the selection the field and the text box last agreed on, so neither sends the other's back
		State.sel = [-1, -1];
		// sent counts the updates the field sent for this session (WasmTextField_SetSelection)
		State.sent = 0;
		State.sendInput = function(Element) {
			var Sent = State.readSel(Element);
			State.sent++;
			_WasmTextField_PageInput(State.session, stringToNewUTF8(Element.value), Sent[0], Sent[1]);
		};
		// held is the field's text at an Enter whose show has not come. With no show within a second, what was typed since
		// is sent as it is. The show comes at Enter's key up, so the second starts again while Enter is down (five times
		// at most: a key up can go missing)
		State.held = null;
		// One input event is one edit, between the start and the end it left as they were. marks has true for each
		// character typed since Enter, so one taken out again is no longer typed, and one from before Enter never was
		State.noteHeld = function(Value, Caret, Data, InputType) {
			var Held = State.held;
			var Old = Held.last;
			// The edit ends at the caret: among equal characters the text alone does not say which one is new
			var Tail = 0;
			while (Tail < Value.length - Caret && Tail < Old.length && Old[Old.length - 1 - Tail] === Value[Value.length - 1 - Tail]) { Tail++; }
			var Head = 0;
			while (Head < Old.length - Tail && Head < Value.length - Tail && Old[Head] === Value[Head]) { Head++; }
			// An edit that also takes text out (a correction, a letter typed over a selection) puts its text in that
			// text's place. Typed for certain are the characters there are more of, and the event's own text when the
			// edit ends with it
			var Replaced = Held.marks.slice(Head, Old.length - Tail);
			var Count = Value.length - Tail - Head;
			var Fresh = Math.max(0, Count - Replaced.length);
			if (typeof Data === "string" && Data.length > 0 && Data.length <= Count && Value.slice(Head + Count - Data.length, Head + Count) === Data) {
				Fresh = Math.max(Fresh, Data.length);
			}
			// A paste or a drop has no text of its own in the event, and is all new
			if (/^insertFrom(Paste|Drop)/.test(InputType || "")) { Fresh = Count; }
			var Put = [];
			for (var Index = 0; Index < Count; Index++) { Put.push(Index >= Count - Fresh || Replaced[Index]); }
			Held.marks = Held.marks.slice(0, Head).concat(Put, Held.marks.slice(Old.length - Tail));
			Held.typed = Value.split("").filter(function(Char, Index) { return Held.marks[Index]; }).join("");
			Held.last = Value;
		};
		State.unhold = function() {
			var Held = State.held;
			if (State.heldTimer) { clearTimeout(State.heldTimer); State.heldTimer = 0; }
			State.held = null;
			return Held;
		};
		State.release = function() {
			if (State.held && State.held.down && State.held.waits < 5 && document.activeElement === State.element) {
				State.held.waits++;
				State.heldTimer = setTimeout(State.release, 1000);
				return;
			}
			var Held = State.unhold();
			var Element = State.element;
			if (!Held || !State.wanted || !Element) { return; }
			if (Element.value !== Held.value) { State.sendInput(Element); } else { State.sendSel(); }
		};
		// The text box draws the caret at the beginning of a selection given in order and at the end of one given
		// backwards, so the ends go in order only for a selection made backwards (sel's third entry)
		State.readSel = function(Element) {
			var Backward = Element.selectionDirection === "backward";
			State.sel = [Element.selectionStart, Element.selectionEnd, Backward];
			return Backward ? [State.sel[0], State.sel[1]] : [State.sel[1], State.sel[0]];
		};
		State.sendSel = function() {
			var Element = State.element;
			if (!State.wanted || !Element || document.activeElement !== Element || State.held) { return; }
			var SameEnd = Element.selectionStart === Element.selectionEnd || (Element.selectionDirection === "backward") === !!State.sel[2];
			if (Element.selectionStart === State.sel[0] && Element.selectionEnd === State.sel[1] && SameEnd) { return; }
			var Sent = State.readSel(Element);
			State.sent++;
			_WasmTextField_PageSelection(State.session, Sent[0], Sent[1]);
		};
		document.addEventListener("selectionchange", State.sendSel);
		// A password box has a field of its own. Browsers remember that a field has held a password: Safari kept its Passwords
		// bar, and Chrome on Android its password keyboard, on a field that was a password input and became a text one again
		State.input = Make("input", "ue-text-field", "text");
		State.password = Make("input", "ue-text-password", "password");
		State.area = Make("textarea", "ue-text-area");
		State.fields = [State.input, State.password, State.area];
		// The keyboard is up when it takes more of the page than a browser bar does (80 CSS pixels), at the page's own
		// scale: a zoomed-in page shows less of itself with no keyboard
		State.viewHeightNow = function() {
			var View = window.visualViewport;
			return View.height * (View.scale || 1);
		};
		State.up = function() {
			return !!window.visualViewport && window.innerHeight - State.viewHeightNow() > 80;
		};
		// Safari opens the keyboard only for a focus made inside the tap's own event: the focus this function's caller makes
		// (from the game thread, outside the event) gives the field the focus there without a keyboard. So the tap that ends
		// after such a focus (needTap) focuses the field again, from nothing, and so does one that finds the field without
		// the focus (Safari takes it when the player closes the keyboard).
		// Only that tap: a field focused inside a tap with no keyboard up has a keyboard the browser does not report (a
		// floating one, a hardware one) or one the player closed, and focusing it again at every touch of the game would
		// end a composition in progress, or bring a closed keyboard back. A tap on the text box asks again
		// (ShowVirtualKeyboard)
		State.needTap = false;
		window.addEventListener("touchend", function() {
			if (!State.wanted) { return; }
			var Focused = document.activeElement === State.element;
			if (Focused && !State.needTap) { return; }
			if (Focused) { State.element.blur(); }
			State.ask();
			State.element.focus({ preventScroll: true });
			State.tapFocus = performance.now();
			State.needTap = false;
		}, true);
		// The game sizes its canvas at a window resize only. A window whose height changed under the pin (a browser bar)
		// left the game the pinned size, stretched over the canvas: the unpin sends the resize (not inside one, InResize)
		State.unpin = function(InResize) {
			if (State.unpinTimer) { clearTimeout(State.unpinTimer); State.unpinTimer = 0; }
			var Canvas = State.pinned;
			if (!Canvas) { return; }
			var Height = Canvas.clientHeight;
			Canvas.style.height = State.pinnedHeight;
			State.pinned = null;
			if (!InResize && Canvas.clientHeight !== Height) { window.dispatchEvent(new Event("resize")); }
			State.watch(Canvas);
		};
		// Safari reports the keyboard closed before it lays the page out, and sends no resize after: a canvas whose size
		// changes within a second and a half of the unpin gets the resize too
		State.watch = function(Canvas) {
			var Width = Canvas.clientWidth;
			var Height = Canvas.clientHeight;
			var End = performance.now() + 1500;
			if (State.watchTimer) { clearInterval(State.watchTimer); }
			State.watchTimer = setInterval(function() {
				if (State.pinned || performance.now() > End) { clearInterval(State.watchTimer); State.watchTimer = 0; return; }
				if (Canvas.clientWidth === Width && Canvas.clientHeight === Height) { return; }
				Width = Canvas.clientWidth;
				Height = Canvas.clientHeight;
				window.dispatchEvent(new Event("resize"));
			}, 100);
		};
		State.pin = function(Canvas) {
			if (!Canvas || State.pinned || Canvas.clientHeight <= 0) { return; }
			State.pinned = Canvas;
			State.pinnedHeight = Canvas.style.height;
			State.pinnedWidth = window.innerWidth;
			Canvas.style.height = Canvas.clientHeight + "px";
		};
		// The keyboard is asked for (a show, the focusing tap): the canvas is held, and a close seen before this gets the
		// time a keyboard takes to come up (closedTimer). The canvas is let go then, but the field still asks for its
		// keyboard (closedBeforeAsk): it may only be late
		State.asked = 0;
		State.closedBeforeAsk = false;
		State.ask = function() {
			if (State.closedTimer) {
				clearTimeout(State.closedTimer);
				State.closedTimer = setTimeout(State.closed, 1500);
				State.closedBeforeAsk = true;
			}
			State.asked = performance.now();
			State.pin(Module["canvas"]);
		};
		// A rotation with the keyboard up: the browser lays the page out for the new orientation before the keyboard is back,
		// so the canvas takes the height it has there without the keyboard and keeps that one.
		// A resize that changes only the window's height leaves the pinned height alone, by design: on some browsers the
		// keyboard opening or closing is itself such a resize, and the page cannot tell it from the player resizing the
		// window (a split screen's divider). Following it would size and clear the canvas at each keyboard, the flash the
		// pin is there to stop; the cost is a canvas that is too tall or too short until the keyboard closes.
		// A keyboard the browser does not report (a floating one, a hardware one) is never seen to close: there the resize is
		// followed once it cannot be the keyboard's opening (two seconds after the keyboard was asked for).
		// A rotation takes the keyboard down and brings it back: a keyboard seen closed then gets a second, not 300 ms,
		// before it counts as closed (rotated, closedTimer). A browser can lay the new orientation out over several resizes,
		// the first with the new width and the old height: for that second the height is taken again at each, until the
		// keyboard is back (its return is a resize too, and the height with it up is not the canvas's own)
		State.width = window.innerWidth;
		State.rotated = 0;
		window.addEventListener("resize", function() {
			if (window.innerWidth !== State.width) {
				State.width = window.innerWidth;
				State.rotated = performance.now();
				if (State.closedTimer) { clearTimeout(State.closedTimer); State.closedTimer = setTimeout(State.closed, 1000); }
			}
			if (window.innerWidth !== State.closedWidth) {
				var Other = State.closedOther;
				var Seen = Other && Other[0] === window.innerWidth ? Other : null;
				if (performance.now() - State.rotated >= 1000) { State.closedWidth = window.innerWidth; }
				else if (Seen || window.innerHeight !== State.closedHeight) {
					State.closedAt(window.innerWidth, Seen ? Seen[1] : 0, Seen ? Seen[2] : 0);
					State.covered = 0;
					State.layout();
				}
			}
			var Canvas = State.pinned;
			if (!Canvas) { return; }
			var Unreported = !State.upSince && !State.closedTimer && performance.now() - State.asked > 2000;
			var Rotating = performance.now() - State.rotated < 1000 && !State.up();
			if (!State.wanted) { State.unpin(true); }
			else if (window.innerWidth !== State.pinnedWidth || Unreported || Rotating) { State.unpin(true); State.pin(Canvas); }
		}, true);
		State.probe = document.createElement("div");
		State.probe.style.cssText = "position:fixed;left:0;top:0;width:0;height:0;visibility:hidden;pointer-events:none;padding-bottom:env(safe-area-inset-bottom)";
		document.body.appendChild(State.probe);
		// Chrome on Android ends the bottom safe-area inset (the gesture bar) while the keyboard is up but still counts that
		// strip in the visual viewport, so the keyboard's top edge is above the viewport's bottom by what the inset lost
		State.inset = function() { return parseFloat(getComputedStyle(State.probe).paddingBottom) || 0; };
		State.closedInset = 0;
		// Measured once the keyboard has landed and while the window is as tall as when the keyboard was last seen closed:
		// a browser bar that hid since changed the inset too, and the bar stood that much above the keyboard. A window
		// that changes its height or only its width with the keyboard up keeps what was measured. A rotation (both change)
		// measures against the last closing at the new width, kept for one other width (closedOther), or not at all. A
		// browser can send the new width a resize before the new height, so a height that changes within a second of the
		// width is the rotation's
		State.closedHeight = 0;
		State.closedWidth = 0;
		State.closedOther = null;
		State.covered = 0;
		State.closedAt = function(Width, Inset, Height) {
			if (Width !== State.closedWidth && State.closedHeight) { State.closedOther = [State.closedWidth, State.closedInset, State.closedHeight]; }
			State.closedWidth = Width;
			State.closedInset = Inset;
			State.closedHeight = Height;
		};
		// Chrome on Android resizes the visual viewport when the keyboard starts to slide up, well before it lands, so a bar
		// shown at once hung over the game with no keyboard under it. The bar waits revealDelay after the keyboard is first
		// seen up, hidden and out of the way of touches, and then fades in over revealFade, as the native Android keyboard's
		// text field does. The page is not told how far the keyboard has come, so both are settings (this function's
		// RevealDelayMs and FadeInMs). A text box that takes over a keyboard already up gets its bar at once
		State.upSince = 0;
		State.bar = null;
		// Chrome on Android opens the keyboard again at a tap anywhere while a field has the focus: a keyboard closed with
		// the back button came back at a touch of the game. A field whose keyboard closed asks for none (inputmode) until
		// the text box asks again; not at once, so a passing report of a closed keyboard does not close one that is up.
		// The canvas is let go then too: a text box can keep a closed keyboard, and the window's height is the game's to
		// follow meanwhile. The show, the focusing tap, or the keyboard seen up again pins it again.
		// Not in Safari (vendor Apple; Chrome on an Android tablet names no Android in its user agent): it gives the
		// keyboard back to the focused field after a menu of its own, which a field that asks for none does not get
		State.closed = function() {
			State.closedTimer = 0;
			var Element = State.element;
			var BeforeAsk = State.closedBeforeAsk;
			State.closedBeforeAsk = false;
			if (!State.wanted || State.up()) { return; }
			State.unpin();
			if (!BeforeAsk && Element && document.activeElement === Element && !/^Apple/.test(navigator.vendor)) { Element.inputMode = "none"; }
		};
		State.layout = function() {
			var View = window.visualViewport;
			var Up = State.up();
			var Now = performance.now();
			if (!Up) {
				State.closedAt(window.innerWidth, State.inset(), window.innerHeight);
				State.covered = 0;
				if (State.upSince && !State.closedTimer) { State.closedTimer = setTimeout(State.closed, Now - State.rotated < 1000 ? 1000 : 300); }
				State.upSince = 0;
				// Safari sends no window resize for the keyboard: a canvas whose window changed under the kept height (the
				// unpin) stayed stretched for the rest of the second
				if (!State.wanted && State.pinned) { State.unpin(); }
			} else {
				State.needTap = false;
				if (!State.upSince) {
					State.upSince = Now;
					// A close seen before this keyboard is over with: the next one seen is this keyboard's own
					if (State.closedTimer) { clearTimeout(State.closedTimer); State.closedTimer = 0; }
					State.closedBeforeAsk = false;
					// A keyboard the browser gave back to the field by itself (its own menu, another app) was not asked for
					if (State.wanted) { State.pin(Module["canvas"]); }
					setTimeout(State.layout, State.revealDelay + 5);
				}
			}
			var Landed = Up && Now - State.upSince >= State.revealDelay;
			if (Landed && window.innerHeight === State.closedHeight) { State.covered = Math.max(0, State.closedInset - State.inset()); }
			var Covered = State.covered;
			State.fields.forEach(function(Element) {
				if (Landed && State.wanted && Element === State.element) {
					Element.style.cssText = State.barCss;
					// A bar taller than what the keyboard leaves gives up its second line, then the space around its text
					// (8 pixels a side)
					var Room = View.height - Covered;
					if (Element.tagName === "TEXTAREA") {
						var LineHeight = parseFloat(getComputedStyle(Element).lineHeight);
						var Rows = Room >= 2 * LineHeight + 16 ? 2 : 1;
						if (Element.rows !== Rows || State.bar !== Element) {
							Element.rows = Rows;
							// A browser brings the caret's line into view at a keystroke only. The line is counted on a
							// copy of the bar holding the text up to the caret (a long line wraps), with the scrollbar a
							// scrolling bar has
							var Caret = Element.selectionDirection === "backward" ? Element.selectionStart : Element.selectionEnd;
							var Copy = Element.cloneNode(false);
							Copy.removeAttribute("id");
							Copy.style.visibility = "hidden";
							Copy.style.pointerEvents = "none";
							Copy.style.overflowY = "scroll";
							Copy.rows = 1;
							Copy.value = Element.value.slice(0, Caret);
							Element.parentNode.appendChild(Copy);
							var Line = Math.round(Copy.scrollHeight / LineHeight) - 1;
							Copy.remove();
							Element.scrollTop = Math.max(0, (Line + 1 - Rows) * LineHeight);
						}
					}
					if (Element.offsetHeight > Room) {
						var Space = Math.max(0, Math.floor((Room - (Element.offsetHeight - 16)) / 2));
						Element.style.borderTopWidth = Space + "px";
						Element.style.borderBottomWidth = Space + "px";
					}
					Element.style.top = Math.max(0, Math.round(View.offsetTop + Room - Element.offsetHeight)) + "px";
					if (State.bar !== Element) {
						State.bar = Element;
						if (State.revealFade > 0 && Element.animate) { Element.animate([{ opacity: 0 }, { opacity: 1 }], { duration: State.revealFade, easing: "linear" }); }
					}
				} else {
					if (State.bar === Element) { State.bar = null; }
					Element.style.cssText = (State.wanted && Element === State.element) ? State.hiddenCss : State.idleCss;
				}
			});
		};
		// Safari moves the page up when the keyboard grows over the field, and never back: each change left the game
		// further up. The page goes home when the keyboard gives room back; moving it while the keyboard grows fights
		// the browser
		State.home = window.scrollY;
		State.viewHeight = 0;
		State.settle = function() {
			var View = window.visualViewport;
			var Height = State.viewHeightNow();
			if (State.upSince && Height > State.viewHeight + 1 && (View.offsetTop > 0 || window.scrollY > State.home)) {
				window.scrollTo(window.scrollX, State.home);
			}
			State.viewHeight = Height;
		};
		if (window.visualViewport) {
			window.visualViewport.addEventListener("resize", State.settle);
			window.visualViewport.addEventListener("resize", State.layout);
			window.visualViewport.addEventListener("scroll", State.layout);
		}
	}
	State.revealDelay = RevealDelayMs;
	State.revealFade = FadeInMs;
	if (State.unpinTimer) { clearTimeout(State.unpinTimer); State.unpinTimer = 0; }
	State.ask();
	if (!State.up()) { State.home = window.scrollY; }
	var Field = Multiline ? State.area : (Kind === 4 ? State.password : State.input);
	var Previous = State.element;
	State.session = Session;
	State.wanted = true;
	State.element = Field;
	// Rendered before it takes the text and the focus: an idle field can do neither
	State.layout();
	Field.inputMode = ["text", "decimal", "url", "email", "text"][Kind] || "text";
	Field.setAttribute("autocorrect", Autocorrect ? "on" : "off");
	Field.setAttribute("enterkeyhint", Multiline ? "enter" : "done");
	var Held = State.unhold();
	var Backward = !!SelectionBackward;
	if (!KeepText) {
		// wasm64: the pointer can arrive as a BigInt (UTF8ToString asserts on one)
		var Text = UTF8ToString(Number(TextAddress));
		// What was typed into the field since Enter (at its caret, wherever that was) goes after the text the commit left
		var Typed = Held ? Held.typed : "";
		if (Field.value !== Text + Typed) { Field.value = Text + Typed; }
		// A field the text box no longer uses holds no text
		if (Previous && Previous !== Field) { Previous.value = ""; }
		State.sel = [SelectionStart, SelectionEnd, Backward];
		State.sent = 0;
		try { Field.setSelectionRange(SelectionStart, SelectionEnd, Backward ? "backward" : "forward"); } catch (e) {}
		if (Typed) {
			try { Field.setSelectionRange(Field.value.length, Field.value.length); } catch (e) {}
			State.sendInput(Field);
		}
	} else {
		if (Previous && Previous !== Field) {
			// The text box changed its kind and kept the keyboard (a password box that shows its text): its text and caret
			// move to the kind's own field
			Field.value = Previous.value;
			try { Field.setSelectionRange(State.sel[0], State.sel[1], State.sel[2] ? "backward" : "forward"); } catch (e) {}
			Previous.value = "";
		}
		// The commit left the text as it was: what was typed since Enter goes to the text box now
		if (Held && Field.value !== Held.value) { State.sendInput(Field); }
		// KeepText 2: the commit selected text in the text box (one that selects all on commit), which the field takes
		else if (KeepText === 2) {
			State.sel = [SelectionStart, SelectionEnd, Backward];
			try { Field.setSelectionRange(SelectionStart, SelectionEnd, Backward ? "backward" : "forward"); } catch (e) {}
		}
	}
	// A tap that just focused the field itself (the touchend listener) is left alone: a second focus would restart the keyboard
	if (!(document.activeElement === Field && performance.now() - (State.tapFocus || 0) < 500)) {
		if (document.activeElement === Field) { Field.blur(); }
		Field.focus({ preventScroll: true });
		State.needTap = !State.up();
	}
	// Also when no focus event came (the field already had the focus, or the browser refused it)
	_WasmTextField_PageFocus(Session, document.activeElement === Field ? 1 : 0);
	State.layout();
});

/** Main thread: the keyboard closes with the field's focus */
EM_JS(void, WasmTextField_Hide, (), {
	var State = typeof Module !== "undefined" ? Module["ueTextField"] : null;
	if (!State || !State.wanted) { return; }
	State.wanted = false;
	State.unhold();
	if (document.activeElement === State.element) { State.element.blur(); }
	// The text is the text box's; the page keeps no copy of it (a password least of all)
	State.fields.forEach(function(Element) { Element.value = ""; });
	if (State.pinned && !State.unpinTimer) { State.unpinTimer = setTimeout(State.unpin, 1000); }
	State.layout();
});

/** Main thread (the page field's input event): the field's whole text and its selection; Address is a UTF-8 string this frees */
extern "C" EMSCRIPTEN_KEEPALIVE void WasmTextField_PageInput(int Session, double Address, int SelectionStart, int SelectionEnd)
{
	using namespace UE::Wasm::TextField;
	char* Utf8 = reinterpret_cast<char*>(UPTRINT(Address));
	if (!Utf8)
	{
		return;
	}
	FPageUpdate* Update = new FPageUpdate{ Session, true, FString(UTF8_TO_TCHAR(Utf8)), SelectionStart, SelectionEnd };
	free(Utf8);
	PostPageUpdate(Update);
}

/** Main thread (Enter's key down in a one-line page field, which Slate gets as the text box's commit) */
extern "C" EMSCRIPTEN_KEEPALIVE void WasmTextField_PageCommit(int Session)
{
	using namespace UE::Wasm::TextField;
	emscripten_proxy_async(emscripten_proxy_get_system_queue(), GGameThread.load(), [](void* Arg)
		{
			const int32 Session = int32(UPTRINT(Arg));
			FPlatformApplicationMisc::QueueWithInput([Session]()
			{
				const TSharedPtr<IVirtualKeyboardEntry> Entry = GEntry.Pin();
				if (Session == GSession && Entry.IsValid())
				{
					GIsCommittedSinceShow = true;
					GHasFieldSentTextSinceCommit = false;
					// The commit's text is what a text box that does not follow the field reads from now on: a show
					// does not always follow Enter
					GEntryTextAtShow = GetEntryText(*Entry);
					GHasEntryFollowedField = false;
				}
			});
		}, reinterpret_cast<void*>(UPTRINT(Session)));
}

/** Main thread (the page field took or lost the focus, or a show ended with or without it) */
extern "C" EMSCRIPTEN_KEEPALIVE void WasmTextField_PageFocus(int Session, int Focused)
{
	using namespace UE::Wasm::TextField;
	FPageFocus* Focus = new FPageFocus{ Session, Focused != 0 };
	if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(), GGameThread.load(), [](void* Arg)
		{
			const TUniquePtr<FPageFocus> Owned(static_cast<FPageFocus*>(Arg));
			FPlatformApplicationMisc::QueueWithInput([Focus = *Owned]() { ApplyPageFocus(Focus.Session, Focus.bFocused); });
		}, Focus))
	{
		delete Focus;
	}
}

/** Main thread (the page field's selection changed and its text did not) */
extern "C" EMSCRIPTEN_KEEPALIVE void WasmTextField_PageSelection(int Session, int SelectionStart, int SelectionEnd)
{
	using namespace UE::Wasm::TextField;
	PostPageUpdate(new FPageUpdate{ Session, false, FString(), SelectionStart, SelectionEnd });
}

FWasmPlatformTextField::~FWasmPlatformTextField()
{
	Hide();
}

void FWasmPlatformTextField::ShowVirtualKeyboard(bool bShow, int32 UserIndex, TSharedPtr<IVirtualKeyboardEntry> TextEntryWidget)
{
	using namespace UE::Wasm::TextField;
	if (!bShow || !TextEntryWidget.IsValid())
	{
		Hide();
		return;
	}

	// A show for the text box that already has the keyboard (a tap on it), with the field's text: the field keeps its
	// text, caret and session. Text still on its way to this thread would otherwise be dropped as an earlier text box's
	const FString Text = GetEntryText(*TextEntryWidget);
	const bool bSameEntry = bShown && GEntry.Pin() == TextEntryWidget;
	const bool bKeepText = bSameEntry && IsFieldTextCurrent(Text);
	const bool bCommitted = GIsCommittedSinceShow;
	GEntryTextAtShow = Text;
	GIsCommittedSinceShow = false;
	GHasEntryFollowedField = false;

	GGameThread = pthread_self();
	bool bBackward = false;
	bool bTakeSelection = false;
	if (bKeepText && bCommitted)
	{
		// A text box that selects its text on commit did so while OnEntrySelectionChanged leaves its carets alone: the
		// field takes that selection with this show
		int32 SelectionStart = 0;
		int32 SelectionEnd = 0;
		if (GetEntrySelection(*TextEntryWidget, Text, SelectionStart, SelectionEnd, bBackward) && SelectionStart != SelectionEnd
			&& (SelectionStart != FMath::Min(GSelectionStart, GSelectionEnd) || SelectionEnd != FMath::Max(GSelectionStart, GSelectionEnd)))
		{
			GSelectionStart = FMath::Clamp(SelectionStart, 0, Text.Len());
			GSelectionEnd = FMath::Clamp(SelectionEnd, 0, Text.Len());
			bTakeSelection = true;
		}
	}
	if (!bKeepText)
	{
		++GSession;
		GPageUpdatesApplied = 0;
		GPageText = Text;
		GPreviousPageText = Text;
		// The field starts with the text box's caret, or at the end of the text when the text box does not say
		int32 SelectionStart = Text.Len();
		int32 SelectionEnd = Text.Len();
		if (!GetEntrySelection(*TextEntryWidget, Text, SelectionStart, SelectionEnd, bBackward))
		{
			SelectionStart = Text.Len();
			SelectionEnd = Text.Len();
		}
		GSelectionStart = FMath::Clamp(SelectionStart, 0, Text.Len());
		GSelectionEnd = FMath::Clamp(SelectionEnd, 0, Text.Len());
		if (const TSharedPtr<IVirtualKeyboardEntry> Previous = GEntry.Pin())
		{
			Previous->OnSelectionChanged.Unbind();
		}
		TextEntryWidget->OnSelectionChanged.BindStatic(&OnEntrySelectionChanged);
	}

	GEntry = TextEntryWidget;
	bShown = true;
	// The keys are the field's once the page says it has the focus (ApplyPageFocus)
	FPlatformApplicationMisc::SetPageTextField(!GIsPageFieldFocused ? EWasmPageTextField::None
		: TextEntryWidget->IsMultilineEntry() ? EWasmPageTextField::MultiLine : EWasmPageTextField::SingleLine);

	FShowRequest* Request = new FShowRequest();
	Request->Session = GSession;
	Request->bKeepText = bKeepText;
	Request->Kind = KindOf(TextEntryWidget->GetVirtualKeyboardType());
	GShownKind = int32(Request->Kind);
	Request->bMultiline = TextEntryWidget->IsMultilineEntry();
	Request->bAutocorrect = IPlatformTextField::ShouldUseVirtualKeyboardAutocorrect(TextEntryWidget);
	Request->RevealDelayMs = GetBarTiming().RevealDelayMs;
	Request->FadeInMs = GetBarTiming().FadeInMs;
	Request->SelectionStart = FMath::Min(GSelectionStart, GSelectionEnd);
	Request->SelectionEnd = FMath::Max(GSelectionStart, GSelectionEnd);
	Request->bSelectionBackward = bBackward && (bTakeSelection || !bKeepText);
	Request->bTakeSelection = bTakeSelection;
	const FTCHARToUTF8 Converted(*Text);
	Request->Utf8Text.Append(Converted.Get(), Converted.Length());
	Request->Utf8Text.Add(0);

	// Neither the text nor its length is logged: it may be a password
	UE_LOGF(LogWasmTextField, Log, "Wasm text field: keyboard asked for text box %d (kind %d, %ls)",
		Request->Session, int32(Request->Kind), Request->bMultiline ? TEXT("several lines") : TEXT("one line"));

	const auto Show = [](void* Arg)
	{
		const TUniquePtr<FShowRequest> Owned(static_cast<FShowRequest*>(Arg));
		const int KeepText = !Owned->bKeepText ? 0 : Owned->bTakeSelection ? 2 : 1;
		WasmTextField_Show(Owned->Session, double(UPTRINT(Owned->Utf8Text.GetData())), KeepText, int(Owned->Kind),
			Owned->bMultiline ? 1 : 0, Owned->bAutocorrect ? 1 : 0, Owned->RevealDelayMs, Owned->FadeInMs,
			Owned->SelectionStart, Owned->SelectionEnd, Owned->bSelectionBackward ? 1 : 0);
	};
	if (emscripten_is_main_runtime_thread())
	{
		Show(Request);
	}
	// Async: Slate does not wait for the page, and the tap's touchend covers a show that arrives before the tap's activation
	else if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), Show, Request))
	{
		delete Request;
	}
}

void FWasmPlatformTextField::Hide()
{
	using namespace UE::Wasm::TextField;
	if (!bShown)
	{
		return;
	}
	bShown = false;
	if (const TSharedPtr<IVirtualKeyboardEntry> Entry = GEntry.Pin())
	{
		Entry->OnSelectionChanged.Unbind();
	}
	GEntry.Reset();
	++GSession;
	// No copy of the text box's text outlives the keyboard (it may be a password)
	GPageText.Empty();
	GPreviousPageText.Empty();
	GEntryTextAtShow.Empty();
	GIsCommittedSinceShow = false;
	GHasEntryFollowedField = false;
	GIsPageFieldFocused = false;
	FPlatformApplicationMisc::SetPageTextField(EWasmPageTextField::None);
	UE_LOGF(LogWasmTextField, Log, "Wasm text field: keyboard closed");
	if (emscripten_is_main_runtime_thread())
	{
		WasmTextField_Hide();
	}
	else
	{
		emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), [](void*) { WasmTextField_Hide(); }, nullptr);
	}
}
