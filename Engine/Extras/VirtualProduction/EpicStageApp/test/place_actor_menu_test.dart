// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'package:epic_common/localizations.dart';
import 'package:epic_common/preferences.dart';
import 'package:epic_common/widgets.dart';
import 'package:epic_stage_app/l10n/generated/app_localizations.dart';
import 'package:epic_stage_app/models/settings/recent_actor_settings.dart';
import 'package:epic_stage_app/models/settings/stage_map_settings.dart';
import 'package:epic_stage_app/models/unreal_actor_creator.dart';
import 'package:epic_stage_app/widgets/elements/place_actor_menu.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:provider/provider.dart';
// shared_preferences comes in through streaming_shared_preferences. The test only uses its in-memory mock storage.
// ignore: depend_on_referenced_packages
import 'package:shared_preferences/shared_preferences.dart';
import 'package:streaming_shared_preferences/streaming_shared_preferences.dart';

/// Projection mode preference that holds a value without a selected root actor or stored settings.
class _FakeProjectionModePreference extends ValueNotifier<ProjectionMode>
    implements PerRootActorPreference<ProjectionMode> {
  _FakeProjectionModePreference(super.value);

  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

/// Stage map settings that only provide a projection mode.
class _FakeStageMapSettings implements StageMapSettings {
  _FakeStageMapSettings(ProjectionMode projectionMode)
      : projectionMode = _FakeProjectionModePreference(projectionMode);

  @override
  final PerRootActorPreference<ProjectionMode> projectionMode;

  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

/// Actor creator that records the types of actors it was asked to create instead of sending requests to an engine.
class _FakeActorCreator implements UnrealActorCreator {
  final List<RecentlyPlacedActorType> createdActorTypes = [];

  @override
  void createLightcard([ActorCreationSettings settings = ActorCreationSettings.defaults]) =>
      createdActorTypes.add(RecentlyPlacedActorType.lightCard);

  @override
  void createFlag([ActorCreationSettings settings = ActorCreationSettings.defaults]) =>
      createdActorTypes.add(RecentlyPlacedActorType.flag);

  @override
  void createChromakeyCard([ActorCreationSettings settings = ActorCreationSettings.defaults]) =>
      createdActorTypes.add(RecentlyPlacedActorType.chromakeyCard);

  @override
  void createColorCorrectionWindow([ActorCreationSettings settings = ActorCreationSettings.defaults]) =>
      createdActorTypes.add(RecentlyPlacedActorType.colorCorrectWindow);

  @override
  void createColorCorrectionRegion([ActorCreationSettings settings = ActorCreationSettings.defaults]) =>
      createdActorTypes.add(RecentlyPlacedActorType.colorCorrectRegion);

  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

final AppLocalizations _strings = lookupAppLocalizations(const Locale('en'));

/// Opens the place actor menu with the stage map in [projectionMode] and [recentlyPlaced] in the recent actor list.
Future<_FakeActorCreator> _openMenu(
  WidgetTester tester, {
  required ProjectionMode projectionMode,
  List<RecentlyPlacedActorData> recentlyPlaced = const [],
}) async {
  tester.view.physicalSize = const Size(1366, 1024);
  tester.view.devicePixelRatio = 1.0;
  addTearDown(tester.view.reset);

  SharedPreferences.setMockInitialValues({});
  final StreamingSharedPreferences persistentPreferences = await StreamingSharedPreferences.instance;
  final recentActorSettings = RecentActorSettings(PreferencesBundle(persistentPreferences, TransientSharedPreferences()));

  // The preferences instance is shared between tests, so replace whatever a previous test left in the list.
  await recentActorSettings.recentlyPlacedActors.setValue(List.of(recentlyPlaced));

  final actorCreator = _FakeActorCreator();

  await tester.pumpWidget(
    MultiProvider(
      providers: [
        Provider<UnrealActorCreator>.value(value: actorCreator),
        Provider<StageMapSettings>.value(value: _FakeStageMapSettings(projectionMode)),
        Provider<RecentActorSettings>.value(value: recentActorSettings),
      ],
      child: MaterialApp(
        localizationsDelegates: [
          ...AppLocalizations.localizationsDelegates,
          ...EpicCommonLocalizations.localizationsDelegates,
        ],
        supportedLocales: AppLocalizations.supportedLocales,
        home: Builder(
          builder: (context) => TextButton(
            onPressed: () => DropDownListMenu.showAtPosition(
              context,
              pivotPosition: const Offset(100, 100),
              builder: (_) => const PlaceActorDropDownMenu(),
            ),
            child: const Text('open'),
          ),
        ),
      ),
    ),
  );

  await tester.tap(find.text('open'));
  await tester.pumpAndSettle();

  return actorCreator;
}

/// Whether each menu item with the given [title] is enabled, in menu order.
List<bool> _itemsEnabled(WidgetTester tester, String title) => tester
    .widgetList<ListMenuSimpleItem>(find.widgetWithText(ListMenuSimpleItem, title))
    .map((item) => item.bIsEnabled)
    .toList();

void main() {
  // The menu scrolls with EpicScrollView, whose shader the app loads at startup.
  setUpAll(() async {
    TestWidgetsFlutterBinding.ensureInitialized();
    await EpicCommonWidgets.preloadShaders();
  });

  testWidgets('UV mode disables actors that cannot be placed in UV space, including recently placed ones',
      (tester) async {
    final actorCreator = await _openMenu(
      tester,
      projectionMode: ProjectionMode.uv,
      recentlyPlaced: const [
        RecentlyPlacedActorData(type: RecentlyPlacedActorType.colorCorrectWindow),
        RecentlyPlacedActorData(type: RecentlyPlacedActorType.lightCard),
      ],
    );

    expect(_itemsEnabled(tester, _strings.actorNameLightCard), [true, true]);
    expect(_itemsEnabled(tester, _strings.actorNameFlag), [true]);
    expect(_itemsEnabled(tester, _strings.actorNameChromakeyCard), [false]);
    expect(_itemsEnabled(tester, _strings.actorNameColorCorrectWindow), [false, false]);
    expect(_itemsEnabled(tester, _strings.actorNameColorCorrectRegion), [false]);

    // Tapping a disabled item neither creates an actor nor closes the menu.
    for (final Finder item in [
      find.text(_strings.actorNameColorCorrectWindow).first,
      find.text(_strings.actorNameColorCorrectWindow).last,
      find.text(_strings.actorNameColorCorrectRegion),
      find.text(_strings.actorNameChromakeyCard),
    ]) {
      await tester.tap(item);
      await tester.pumpAndSettle();
    }

    expect(actorCreator.createdActorTypes, isEmpty);
    expect(find.byType(PlaceActorDropDownMenu), findsOneWidget);

    await tester.tap(find.text(_strings.actorNameLightCard).first);
    await tester.pumpAndSettle();

    expect(actorCreator.createdActorTypes, [RecentlyPlacedActorType.lightCard]);
    expect(find.byType(PlaceActorDropDownMenu), findsNothing);
  });

  testWidgets('Dome mode keeps every actor type available', (tester) async {
    final actorCreator = await _openMenu(
      tester,
      projectionMode: ProjectionMode.azimuthal,
      recentlyPlaced: const [RecentlyPlacedActorData(type: RecentlyPlacedActorType.colorCorrectWindow)],
    );

    expect(_itemsEnabled(tester, _strings.actorNameLightCard), [true]);
    expect(_itemsEnabled(tester, _strings.actorNameFlag), [true]);
    expect(_itemsEnabled(tester, _strings.actorNameChromakeyCard), [true]);
    expect(_itemsEnabled(tester, _strings.actorNameColorCorrectWindow), [true, true]);
    expect(_itemsEnabled(tester, _strings.actorNameColorCorrectRegion), [true]);

    // The last Color Correct Window entry is the recently placed one.
    await tester.tap(find.text(_strings.actorNameColorCorrectWindow).last);
    await tester.pumpAndSettle();

    expect(actorCreator.createdActorTypes, [RecentlyPlacedActorType.colorCorrectWindow]);
  });
}
