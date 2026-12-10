// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'package:epic_common/localizations.dart';
import 'package:epic_stage_app/l10n/generated/app_localizations.dart';
import 'package:epic_stage_app/models/unreal_actor_manager.dart';
import 'package:epic_stage_app/models/unreal_types.dart';
import 'package:epic_stage_app/utilities/constants.dart';
import 'package:epic_stage_app/widgets/screens/connect/views/n_display_selector_dialog.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:provider/provider.dart';

/// Actor manager that serves a fixed list of nDisplay root actors without an engine connection.
class _FakeActorManager implements UnrealActorManager {
  _FakeActorManager(this.rootActors);

  final Set<UnrealObject> rootActors;

  @override
  Set<UnrealObject> getActorsOfClass(String className) =>
      className == nDisplayRootActorClassName ? rootActors : <UnrealObject>{};

  @override
  void watchClassName(String className, ActorUpdateCallback callback) {}

  @override
  void stopWatchingClassName(String className, ActorUpdateCallback callback) {}

  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

/// Opens the selector over a screen as short as an iPad mini in landscape (744pt).
/// The width is wider than the device's 1133pt because the Ahem test font renders button labels wider than Inter does.
Future<void> _openSelector(WidgetTester tester, {required int actorCount, bool bIsAlreadyConnected = false}) async {
  tester.view.physicalSize = const Size(1366, 744);
  tester.view.devicePixelRatio = 1.0;
  addTearDown(tester.view.reset);

  // showIfNotOpen tracks the open dialog statically, so clear it in case a previous test left one open.
  addTearDown(() => NDisplaySelectorDialog.activeDialogFuture = null);

  final actorManager = _FakeActorManager({
    for (int i = 0; i < actorCount; ++i) UnrealObject(path: '/Game/Map.Map:nDisplay_$i', name: 'nDisplay_$i'),
  });

  await tester.pumpWidget(
    Provider<UnrealActorManager>.value(
      value: actorManager,
      child: MaterialApp(
        localizationsDelegates: [
          ...AppLocalizations.localizationsDelegates,
          ...EpicCommonLocalizations.localizationsDelegates,
        ],
        supportedLocales: AppLocalizations.supportedLocales,
        home: Builder(
          builder: (context) => TextButton(
            onPressed: () => NDisplaySelectorDialog.showIfNotOpen(context, bIsAlreadyConnected: bIsAlreadyConnected),
            child: const Text('open'),
          ),
        ),
      ),
    ),
  );

  await tester.tap(find.text('open'));
  await tester.pumpAndSettle();
}

void main() {
  testWidgets('Connect and Cancel stay on screen when there are many root actors', (tester) async {
    await _openSelector(tester, actorCount: 40);

    expect(tester.takeException(), isNull, reason: 'dialog layout should not overflow');
    expect(find.text('Cancel').hitTestable(), findsOneWidget);
    expect(find.text('Connect').hitTestable(), findsOneWidget);

    // The list scrolls so the last actor can still be selected.
    await tester.scrollUntilVisible(find.text('nDisplay_39'), 200, scrollable: find.byType(Scrollable).last);
    await tester.tap(find.text('nDisplay_39'));
    await tester.pumpAndSettle();

    await tester.tap(find.text('Connect'));
    await tester.pumpAndSettle();

    expect(find.byType(NDisplaySelectorDialog), findsNothing);
  });

  testWidgets('Proceed is visible but disabled before a selection when already connected', (tester) async {
    await _openSelector(tester, actorCount: 40, bIsAlreadyConnected: true);

    expect(tester.takeException(), isNull);
    expect(find.text('Cancel'), findsNothing);
    expect(find.text('Proceed').hitTestable(), findsOneWidget);

    await tester.tap(find.text('Proceed'));
    await tester.pumpAndSettle();
    expect(find.byType(NDisplaySelectorDialog), findsOneWidget, reason: 'Proceed does nothing without a selection');
  });

  testWidgets('A short list does not scroll', (tester) async {
    await _openSelector(tester, actorCount: 2);

    expect(tester.takeException(), isNull);
    expect(find.text('nDisplay_0').hitTestable(), findsOneWidget);
    expect(find.text('nDisplay_1').hitTestable(), findsOneWidget);
    expect(find.text('Connect').hitTestable(), findsOneWidget);
  });
}
