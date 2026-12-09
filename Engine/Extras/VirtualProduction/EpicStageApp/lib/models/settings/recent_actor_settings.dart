// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import 'package:epic_common/preferences.dart';
import 'package:epic_common/utilities/json.dart';
import 'package:streaming_shared_preferences/streaming_shared_preferences.dart';

import '../../utilities/streaming_preferences_extensions.dart';
import 'stage_map_settings.dart';

enum RecentlyPlacedActorType {
  lightCard(bCanPlaceInUVMode: true),
  chromakeyCard(bCanPlaceInUVMode: false),
  flag(bCanPlaceInUVMode: true),
  colorCorrectWindow(bCanPlaceInUVMode: false),
  colorCorrectRegion(bCanPlaceInUVMode: false);

  const RecentlyPlacedActorType({required this.bCanPlaceInUVMode});

  /// Whether this type of actor can be placed while the stage map is in UV projection mode.
  /// Only light cards and flags can be placed in UV space. The engine leaves any other actor at the stage's default
  /// view point instead of where the user placed it, and UV mode doesn't show it. The engine's Light Card Editor also
  /// blocks chromakey cards in UV mode.
  final bool bCanPlaceInUVMode;

  /// Whether this type of actor can be placed while the stage map uses the given [projectionMode].
  bool canPlaceInProjectionMode(ProjectionMode projectionMode) =>
      projectionMode != ProjectionMode.uv || bCanPlaceInUVMode;
}

/// Data about an actor the user recently placed.
class RecentlyPlacedActorData {
  const RecentlyPlacedActorData({this.name, required this.type, this.templatePath});

  RecentlyPlacedActorData.fromJson(Map<String, dynamic> json)
      : name = json['Name'],
        type = jsonToEnumValue(json['Type'], RecentlyPlacedActorType.values) ?? RecentlyPlacedActorType.lightCard,
        templatePath = json['TemplatePath'];

  /// The name to show for the actor. If null, use the default name for the [type].
  final String? name;

  /// The type of actor to create.
  final RecentlyPlacedActorType type;

  /// The path to the template used to create the actor.
  final String? templatePath;

  @override
  bool operator ==(Object other) {
    if (identical(this, other)) {
      return true;
    }

    if (other.runtimeType != runtimeType) {
      return false;
    }

    return other is RecentlyPlacedActorData && other.type == type && other.templatePath == templatePath;
  }

  Map<String, dynamic> toJson() {
    return {
      'Name': name,
      'Type': enumToJsonValue(type),
      'TemplatePath': templatePath,
    };
  }
}

/// Holds settings about actors that the user recently placed.
class RecentActorSettings {
  RecentActorSettings(PreferencesBundle preferences)
      : recentlyPlacedActors = preferences.persistent.getRecentlyPlacedActorList(
          'common.recentlyPlacedActors',
          defaultValue: [],
        );

  /// The last time the actor with the given path was selected.
  final Preference<List<RecentlyPlacedActorData>> recentlyPlacedActors;

  /// Add a recently placed actor (or move it to the top of the list if it's already in the list).
  void addRecentlyPlacedActor(RecentlyPlacedActorData actorData) {
    const int historyLength = 5;

    final List<RecentlyPlacedActorData> actorList = recentlyPlacedActors.getValue();

    actorList.remove(actorData);
    actorList.insert(0, actorData);

    while (actorList.length > historyLength) {
      actorList.removeLast();
    }

    recentlyPlacedActors.setValue(actorList);
  }
}
