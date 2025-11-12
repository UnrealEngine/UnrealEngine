# Copyright Epic Games, Inc. All Rights Reserved.

from PySide6 import QtGui, QtWidgets
from PySide6.QtWidgets import (
    QHBoxLayout, QPushButton,
    QSizePolicy, QVBoxLayout, QWidget, QGroupBox
)

from switchboard import switchboard_widgets as sb_widgets
from switchboard.config import CONFIG
from switchboard.sbcache import SBCache
from switchboard.switchboard_logging import LOGGER
from switchboard.devices.unreal.plugin_unreal import DeviceUnreal


class nDisplayToolsUI(QWidget):
    '''
    UI for nDisplay Tools tab that allows setting Media Profiles and
    applying Live Link presets to the nDisplay cluster at runtime.
    '''

    def __init__(self, parent: QWidget, plugin_ndisplay):
        QWidget.__init__(self, parent)

        self.plugin_ndisplay = plugin_ndisplay

        # Main layout
        layout = QVBoxLayout(self)
        layout.setSpacing(10)

        # Media Profile section
        media_profile_group = self.create_media_profile_section()
        layout.addWidget(media_profile_group)

        # Live Link Preset section
        livelink_preset_group = self.create_livelink_preset_section()
        layout.addWidget(livelink_preset_group)

        # Timecode section
        timecode_group = self.create_timecode_section()
        layout.addWidget(timecode_group)

        # Add stretch to push everything to the top
        layout.addStretch()

        # Listen for clipboard changes to auto-refresh
        QtWidgets.QApplication.clipboard().dataChanged.connect(
            self.on_clipboard_changed)

        # Listen for asset additions from clipboard operations
        DeviceUnreal.static_signals.clipboard_assets_added_signal.connect(
            self.on_assets_added_via_clipboard)

        # Listen for project asset scans/updates
        DeviceUnreal.static_signals.project_assets_updated_signal.connect(
            self.on_project_assets_updated)

        # Listen for nDisplay config file changes
        self.plugin_ndisplay.csettings['ndisplay_config_file'].signal_setting_changed.connect(
            self.on_config_changed)

        # Listen for default media profile/livelink preset changes
        self.plugin_ndisplay.csettings['mediaprofile'].signal_setting_changed.connect(
            self.on_default_settings_changed)
        self.plugin_ndisplay.csettings['livelink_preset'].signal_setting_changed.connect(
            self.on_default_settings_changed)

        # Initial population of combo boxes
        self.refresh_media_profiles()
        self.refresh_livelink_presets()

    def scan_project_assets(self):
        '''Scans project for assets and updates cache, following UAssetSetting pattern'''
        DeviceUnreal.analyze_project_assets()

    def on_project_assets_updated(self):
        '''Called when project assets are updated from any source'''
        self.refresh_media_profiles()
        self.refresh_livelink_presets()

    def on_config_changed(self, old_value, new_value):
        '''Called when nDisplay config file changes - update default selections'''
        # When config changes, refresh dropdown contents from SBCache first
        # as the loaded config might be from a different project with different assets
        self.refresh_media_profiles()
        self.refresh_livelink_presets()

        # Then update dropdown selections to match defaults
        self._set_default_media_profile()
        self._set_default_livelink_preset()

    def on_default_settings_changed(self, old_value, new_value):
        '''Called when default media profile or livelink preset settings change'''
        # Update dropdown selections to reflect new defaults
        self._set_default_media_profile()
        self._set_default_livelink_preset()

    def _set_default_media_profile(self):
        '''Sets the media profile combo box to the default value from nDisplay device settings'''
        # Get default media profile from nDisplay class settings
        default_gamepath = self.plugin_ndisplay.csettings['mediaprofile'].get_value()

        if default_gamepath:
            # Find the item in combo box that matches this gamepath
            for i in range(self.media_profile_combo.count()):
                if self.media_profile_combo.itemData(i) == default_gamepath:
                    self.media_profile_combo.setCurrentIndex(i)
                    break

    def _set_default_livelink_preset(self):
        '''Sets the livelink preset combo box to the default value from nDisplay device settings'''
        # Get default livelink preset from nDisplay class settings
        default_gamepath = self.plugin_ndisplay.csettings['livelink_preset'].get_value()

        if default_gamepath:
            # Find the item in combo box that matches this gamepath
            for i in range(self.livelink_preset_combo.count()):
                if self.livelink_preset_combo.itemData(i) == default_gamepath:
                    self.livelink_preset_combo.setCurrentIndex(i)
                    break

    def create_media_profile_section(self) -> QGroupBox:
        '''Creates the Media Profile section of the UI'''
        group_box = QGroupBox("Media Profile")
        layout = QVBoxLayout()

        # Combo box and buttons layout
        controls_layout = QHBoxLayout()

        # Media Profile combo box
        self.media_profile_combo = sb_widgets.SearchableComboBox(self)
        self.media_profile_combo.setEditable(False)
        self.media_profile_combo.setSizePolicy(
            QSizePolicy.Expanding, QSizePolicy.Preferred)
        self.media_profile_combo.setMinimumWidth(300)
        self.media_profile_combo.setToolTip(
            "Select a Media Profile or paste a path from the Content Browser")
        controls_layout.addWidget(self.media_profile_combo)

        # Refresh button
        self.media_profile_refresh_btn = QPushButton()
        self.media_profile_refresh_btn.setIcon(
            QtGui.QIcon(':/icons/images/icon_refresh.png'))
        self.media_profile_refresh_btn.setToolTip("Scan project for Media Profiles")
        self.media_profile_refresh_btn.clicked.connect(
            self.scan_project_assets)
        self.media_profile_refresh_btn.setMaximumWidth(30)
        controls_layout.addWidget(self.media_profile_refresh_btn)

        # Set button
        self.media_profile_set_btn = QPushButton("Set")
        self.media_profile_set_btn.setToolTip(
            "Apply the selected Media Profile to the nDisplay cluster, or clear if (None) is selected")
        self.media_profile_set_btn.clicked.connect(
            self.on_set_media_profile)
        controls_layout.addWidget(self.media_profile_set_btn)

        layout.addLayout(controls_layout)
        group_box.setLayout(layout)

        return group_box

    def create_livelink_preset_section(self) -> QGroupBox:
        '''Creates the Live Link Preset section of the UI'''
        group_box = QGroupBox("Live Link Preset")
        layout = QVBoxLayout()

        # Combo box and buttons layout
        controls_layout = QHBoxLayout()

        # Live Link Preset combo box
        self.livelink_preset_combo = sb_widgets.SearchableComboBox(self)
        self.livelink_preset_combo.setEditable(False)
        self.livelink_preset_combo.setSizePolicy(
            QSizePolicy.Expanding, QSizePolicy.Preferred)
        self.livelink_preset_combo.setMinimumWidth(300)
        self.livelink_preset_combo.setToolTip(
            "Select a Live Link Preset or paste a path from the Content Browser")
        controls_layout.addWidget(self.livelink_preset_combo)

        # Refresh button
        self.livelink_preset_refresh_btn = QPushButton()
        self.livelink_preset_refresh_btn.setIcon(
            QtGui.QIcon(':/icons/images/icon_refresh.png'))
        self.livelink_preset_refresh_btn.setToolTip("Scan project for Live Link Presets")
        self.livelink_preset_refresh_btn.clicked.connect(
            self.scan_project_assets)
        self.livelink_preset_refresh_btn.setMaximumWidth(30)
        controls_layout.addWidget(self.livelink_preset_refresh_btn)

        # Set button
        self.livelink_preset_set_btn = QPushButton("Set")
        self.livelink_preset_set_btn.setToolTip(
            "Apply the selected Live Link Preset to the nDisplay cluster, or remove all sources if (None) is selected")
        self.livelink_preset_set_btn.clicked.connect(
            self.on_set_livelink_preset)
        controls_layout.addWidget(self.livelink_preset_set_btn)

        layout.addLayout(controls_layout)
        group_box.setLayout(layout)

        return group_box

    def create_timecode_section(self) -> QGroupBox:
        '''Creates the Timecode section of the UI'''
        group_box = QGroupBox("Timecode")
        layout = QVBoxLayout()

        # Buttons layout
        controls_layout = QHBoxLayout()

        # Reinitialize button
        self.timecode_reinitialize_btn = QPushButton("Reinitialize Provider")
        self.timecode_reinitialize_btn.setToolTip(
            "Reinitialize the current timecode provider on the nDisplay cluster")
        self.timecode_reinitialize_btn.clicked.connect(
            self.on_reinitialize_timecode_provider)
        controls_layout.addWidget(self.timecode_reinitialize_btn)

        # Add stretch to push button to the left
        controls_layout.addStretch()

        layout.addLayout(controls_layout)
        group_box.setLayout(layout)

        return group_box

    def refresh_media_profiles(self):
        '''Refreshes the Media Profile combo box with assets from the cache'''
        self.media_profile_combo.clear()

        # Add empty option first
        self.media_profile_combo.addItem("(None)", "")

        # Query media profiles from cache
        project = SBCache().query_project(CONFIG.UPROJECT_PATH.get_value())
        if project:
            assets = SBCache().query_assets_by_classname(
                project=project,
                classnames=DeviceUnreal.MEDIAPROFILE_CLASS_NAMES)

            # Sort assets by name
            assets = sorted(assets, key=lambda x: x.name)

            # Add to combo box
            for asset in assets:
                self.media_profile_combo.addItem(asset.name, asset.gamepath)

        # Set default value from nDisplay device settings
        self._set_default_media_profile()

    def refresh_livelink_presets(self):
        '''Refreshes the Live Link Preset combo box with assets from the cache'''
        self.livelink_preset_combo.clear()

        # Add empty option first
        self.livelink_preset_combo.addItem("(None)", "")

        # Query livelink presets from cache
        project = SBCache().query_project(CONFIG.UPROJECT_PATH.get_value())
        if project:
            assets = SBCache().query_assets_by_classname(
                project=project,
                classnames=DeviceUnreal.LIVELINKPRESET_CLASS_NAMES)

            # Sort assets by name
            assets = sorted(assets, key=lambda x: x.name)

            # Add to combo box
            for asset in assets:
                self.livelink_preset_combo.addItem(asset.name, asset.gamepath)

        # Set default value from nDisplay device settings
        self._set_default_livelink_preset()

    def on_clipboard_changed(self):
        '''Called when clipboard content changes - auto-refresh if relevant assets were pasted'''
        clipboard = QtWidgets.QApplication.clipboard()
        mime_data = clipboard.mimeData()

        if mime_data.hasText():
            text = mime_data.text()

            # Check if it looks like an Unreal asset reference
            if '/Game/' in text or '/Script/' in text:
                # Refresh both combo boxes since we don't know what was pasted
                self.refresh_media_profiles()
                self.refresh_livelink_presets()

    def on_assets_added_via_clipboard(self):
        '''Called when assets are confirmed to be added via clipboard operations'''
        # Refresh both combo boxes since new assets were added to the database
        self.refresh_media_profiles()
        self.refresh_livelink_presets()

    def get_connected_devices(self):
        '''Returns a list of connected nDisplay devices'''
        devices = []
        if hasattr(self.plugin_ndisplay, 'active_unreal_devices'):
            for device in self.plugin_ndisplay.active_unreal_devices:
                if device.device_type == "nDisplay" and device.is_connected_and_authenticated():
                    devices.append(device)
        return devices

    def on_set_media_profile(self):
        '''Sets the selected Media Profile on the cluster or clears it if (None) is selected'''
        devices = self.get_connected_devices()
        if not devices:
            LOGGER.warning("No connected nDisplay devices found")
            return

        # Get selected media profile gamepath
        current_index = self.media_profile_combo.currentIndex()
        if current_index > 0:  # (None) is 0
            gamepath = self.media_profile_combo.currentData()
            if gamepath:
                # Ensure proper formatting of the game path
                if not gamepath.endswith('.uasset'):
                    # Extract the asset name and construct the full path
                    parts = gamepath.split('/')
                    asset_name = parts[-1] if parts else ''
                    gamepath = f"{gamepath}.{asset_name}"

                exec_str = f"MediaProfile.Set {gamepath}"

                try:
                    devices[0].console_exec_cluster(devices, exec_str)
                    LOGGER.info(f"Set Media Profile: {gamepath}")
                except Exception as e:
                    LOGGER.error(f"Failed to set Media Profile: {e}")
        else:
            # "(None)" is selected - clear the media profile
            exec_str = "MediaProfile.Clear"
            try:
                devices[0].console_exec_cluster(devices, exec_str)
                LOGGER.info("Cleared Media Profile")
            except Exception as e:
                LOGGER.error(f"Failed to clear Media Profile: {e}")

    def on_set_livelink_preset(self):
        '''Sets the selected Live Link Preset on the cluster or removes all sources if (None) is selected'''
        devices = self.get_connected_devices()
        if not devices:
            LOGGER.warning("No connected nDisplay devices found")
            return

        # Get selected livelink preset gamepath
        current_index = self.livelink_preset_combo.currentIndex()
        if current_index > 0:  # Non-None selection
            gamepath = self.livelink_preset_combo.currentData()
            if gamepath:
                # Use the helper method from DeviceUnreal to format the command
                try:
                    # Create a temporary device instance to use the helper method
                    temp_device = devices[0]
                    exec_str = temp_device.exec_command_for_livelink_preset(gamepath)

                    devices[0].console_exec_cluster(devices, exec_str)
                    LOGGER.info(f"Set Live Link Preset: {gamepath}")
                except Exception as e:
                    LOGGER.error(f"Failed to set Live Link Preset: {e}")
        else:
            # "(None)" is selected - clear all LiveLink sources
            exec_str = "LiveLink.Preset.Clear"
            try:
                devices[0].console_exec_cluster(devices, exec_str)
                LOGGER.info("Cleared all Live Link sources")
            except Exception as e:
                LOGGER.error(f"Failed to clear Live Link sources: {e}")

    def on_reinitialize_timecode_provider(self):
        '''Reinitializes the timecode provider on the nDisplay cluster'''
        devices = self.get_connected_devices()
        if not devices:
            LOGGER.warning("No connected nDisplay devices found")
            return

        exec_str = "TimecodeProvider.Reinitialize"
        try:
            devices[0].console_exec_cluster(devices, exec_str)
            LOGGER.info("Reinitializing timecode provider")
        except Exception as e:
            LOGGER.error(f"Failed to reinitialize timecode provider: {e}")
