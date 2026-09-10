// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaVisualizerLinux.h"
#include "UbaVisualizer.h"
#include "UbaVisualizerMenu.h"
#include "UbaVisualizerBackendGL.h"
#include "UbaVisualizerLiveTest.h"
#include "UbaTraceChannel.h"
#include "UbaLogger.h"
#include "UbaVisualizerLinuxApi.h"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

namespace uba
{
	namespace
	{
		class LinuxHost;
		class LinuxView final : public Visualizer
		{
		public:
			LinuxView(VisualizerConfig& config, Logger& logger, VisualizerBackendGL& backend, LinuxHost& host);
			void Redraw(bool) override;
			void UpdateScrollbars(bool redraw) override;
			void PostNewTitle(const StringView& title) override;
			void StopUpdate() override {}
			bool HasFocus() const override;
			void GetFontMetrics(int& height, int& offset, int requested) override { height = requested; offset = 0; }
			bool UpdateSelection() override;
			void SchedulePanelAnimation(bool) override;
			void CopyTextToClipboard(const TString& text) override;
			void PaintEmptyScreen(PaintContext& context) override;
			void ExecutePlatformMenuCommand(u32 command) override;
			void MarkSettingsDirty() override;
			bool OpenFile(const char* path, u32 replay);
			bool Click(POINT point, bool doubleClick);
			void Key(xkb_keysym_t key, const char* utf8, bool control, bool shift);
			LinuxHost& host;
		};

		class LinuxHost
		{
		public:
			static constexpr int TitleHeight = 28;
			const VisualizerLinuxOptions& options;
			VisualizerLinuxLibraries libraries; // Outlives every desktop object below.
			LoggerWithWriter logger{g_consoleLogWriter};
			wl_display* display = nullptr;
			wl_registry* registry = nullptr;
			wl_compositor* compositor = nullptr;
			wl_shm* shm = nullptr;
			wl_seat* seat = nullptr;
			wl_pointer* pointer = nullptr;
			wl_keyboard* keyboard = nullptr;
			wl_surface* surface = nullptr;
			wl_surface* cursorSurface = nullptr;
			wl_cursor_theme* cursorTheme = nullptr;
			xdg_wm_base* shell = nullptr;
			xdg_surface* shellSurface = nullptr;
			xdg_toplevel* toplevel = nullptr;
			wp_viewporter* viewporter = nullptr;
			wp_viewport* viewport = nullptr;
			wp_fractional_scale_manager_v1* scaleManager = nullptr;
			wp_fractional_scale_v1* fractionalScale = nullptr;
			wl_callback* frameCallback = nullptr;
			wl_data_device_manager* dataManager = nullptr;
			wl_data_device* dataDevice = nullptr;
			wl_data_source* clipboardSource = nullptr;
			xkb_context* xkbContext = nullptr;
			xkb_keymap* keymap = nullptr;
			xkb_state* keyState = nullptr;
			EGLDisplay eglDisplay = EGL_NO_DISPLAY;
			EGLContext eglContext = EGL_NO_CONTEXT;
			EGLSurface eglSurface = EGL_NO_SURFACE;
			wl_egl_window* eglWindow = nullptr;
			std::unique_ptr<VisualizerBackendGL> backend;
			std::unique_ptr<LinuxView> view;
			std::unique_ptr<TraceChannel> channel;
			std::unique_ptr<LinuxLiveTraceTest> liveTest;
			bool liveTestFinished = false;
			std::string title = "UbaVisualizer", clipboard;
			struct ClipboardWrite { int fd; std::string text; size_t offset = 0; };
			std::vector<ClipboardWrite> clipboardWrites;
			POINT point = {-1,-1}, dragPoint = {};
			float surfaceX = 0, surfaceY = 0, scale = 1;
			int width = 1500, height = 1000;
			int normalWidth = 1500, normalHeight = 1000;
			bool maximized = false, settingsDirty = false;
			int64_t settingsSaveAt = 0;
			u32 settingsSaveCount = 0;
			u32 serial = 0;
			bool configured = false, running = true, dirty = true, focused = false, dragging = false, failed = false;
			bool control = false, shift = false;
			bool leftDragPending = false, lastClickValid = false;
			u32 lastClickTime = 0;
			POINT lastClickPoint = {}, dragOrigin = {};
			Visualizer::HitTestResult lastClickTarget;
			struct WheelAxis { double distance = 0; int discrete = 0; bool hasDiscrete = false, stopped = false; };
			WheelAxis wheel[2];
			u32 wheelSource = WL_POINTER_AXIS_SOURCE_WHEEL;
			bool resizeFrame = false;
			int repeatRate = 0, repeatDelay = 0;
			u32 repeatKey = 0;
			struct Clock
			{
				using time_point = int64_t;
				static time_point now() { timespec ts{}; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec*1000+ts.tv_nsec/1000000; }
			};
			Clock::time_point nextRepeat{};
			unsigned frames = 0;

			explicit LinuxHost(const VisualizerLinuxOptions& o) : options(o) {}
			~LinuxHost()
			{
				liveTest.reset(); channel.reset(); view.reset(); backend.reset();
				for (auto& write : clipboardWrites) close(write.fd);
				if (eglDisplay != EGL_NO_DISPLAY)
				{
					eglMakeCurrent(eglDisplay,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
					if (eglSurface != EGL_NO_SURFACE) eglDestroySurface(eglDisplay,eglSurface);
					if (eglContext != EGL_NO_CONTEXT) eglDestroyContext(eglDisplay,eglContext);
					eglTerminate(eglDisplay);
				}
				if (eglWindow) wl_egl_window_destroy(eglWindow);
				if (frameCallback) wl_callback_destroy(frameCallback);
				if (clipboardSource) wl_data_source_destroy(clipboardSource);
				if (dataDevice) wl_data_device_release(dataDevice);
				if (dataManager) wl_data_device_manager_destroy(dataManager);
				if (cursorTheme) wl_cursor_theme_destroy(cursorTheme);
				if (cursorSurface) wl_surface_destroy(cursorSurface);
				if (pointer) wl_pointer_release(pointer);
				if (keyboard) wl_keyboard_release(keyboard);
				if (seat) wl_seat_release(seat);
				if (keyState) xkb_state_unref(keyState);
				if (keymap) xkb_keymap_unref(keymap);
				if (xkbContext) xkb_context_unref(xkbContext);
				if (fractionalScale) wp_fractional_scale_v1_destroy(fractionalScale);
				if (viewport) wp_viewport_destroy(viewport);
				if (scaleManager) wp_fractional_scale_manager_v1_destroy(scaleManager);
				if (viewporter) wp_viewporter_destroy(viewporter);
				if (toplevel) xdg_toplevel_destroy(toplevel);
				if (shellSurface) xdg_surface_destroy(shellSurface);
				if (surface) wl_surface_destroy(surface);
				if (shell) xdg_wm_base_destroy(shell);
				if (shm) wl_shm_destroy(shm);
				if (compositor) wl_compositor_destroy(compositor);
				if (registry) wl_registry_destroy(registry);
				if (display) wl_display_disconnect(display);
			}
			void Error(const char* text) { logger.Error(TC("%s"),text); failed = true; running = false; }
			bool CanWriteSettings() const
			{
				if(!options.settingsTest.empty())
					return options.settingsTest=="write"||options.settingsTest=="disable"||options.settingsTest=="manual"||options.settingsTest=="close";
				// Regression captures must never rewrite the source-tree fixture
				// configs or the user's default profile.
				return !options.smokeFrames&&!options.selfTest&&!options.liveTest;
			}
			void QueueSettingsSave()
			{
				settingsDirty=true;
				settingsSaveAt=view&&view->m_config.AutoSaveSettings&&CanWriteSettings()?Clock::now()+400:0;
			}
			bool SaveSettings(bool force, bool feedback = false)
			{
				if(!view||!CanWriteSettings())return true;
				if(!force&&(!settingsDirty||!view->m_config.AutoSaveSettings))return true;
				view->m_config.width=u32(normalWidth);
				view->m_config.height=u32(normalHeight);
				view->m_config.placementInPixels=false;
				bool ok=view->SaveConfig();
				settingsSaveAt=0; // On failure retry on the next edit/explicit save, not in a busy loop.
				if(ok){settingsDirty=false;++settingsSaveCount;}
				if(feedback||!ok)
				{
					view->m_zoomFeedbackText=ok?TC("Settings saved"):TC("Could not save settings (see console)");
					view->m_zoomFeedbackUntil=GetTime()+MsToTime(2500);
					dirty=true;
				}
				if(!ok)logger.Error(TC("Unable to save visualizer settings to %s"),view->m_config.filename.c_str());
				return ok;
			}
			std::string SettingsPath()
			{
				if(!options.config.empty())
				{
					if(options.config[0]=='/')return options.config;
					char cwd[PATH_MAX];
					if(!getcwd(cwd,sizeof(cwd))){Error("Cannot resolve the relative settings path");return {};}
					return std::string(cwd)+"/"+options.config;
				}
				const char* root=std::getenv("XDG_CONFIG_HOME");
				if(root&&root[0]=='/')return std::string(root)+"/UbaVisualizer/settings.toml";
				const char* home=std::getenv("HOME");
				if(home&&home[0]=='/')return std::string(home)+"/.config/UbaVisualizer/settings.toml";
				Error("Set HOME or an absolute XDG_CONFIG_HOME, or supply -config=/path/settings.toml");
				return {};
			}
			void Resize()
			{
				if (!eglWindow) return;
				wl_egl_window_resize(eglWindow,int(std::round(float(width)*scale)),int(std::round(float(height)*scale)),0,0);
				if (viewport) wp_viewport_set_destination(viewport,width,height);
				if (backend)
				{
					backend->SetScale(scale); backend->Resize(width,height);
					view->m_clientWidth = width; view->m_clientHeight = height-TitleHeight;
					view->RecalculateLayout(); view->UpdateScrollbars(false);
					if(!maximized)
					{
						normalWidth=width;normalHeight=height;
						if(view->m_config.width!=u32(width)||view->m_config.height!=u32(height))
						{
							view->m_config.width=u32(width);view->m_config.height=u32(height);
							QueueSettingsSave();
						}
					}
				}
				dirty = true;
				resizeFrame = true;
			}
			void SetTitle(const StringView& text)
			{
				title.assign(text.data,text.count);
				if (toplevel) xdg_toplevel_set_title(toplevel,title.c_str());
				dirty = true;
			}
			void SetClipboard(const TString& text)
			{
				if (!dataDevice || !serial) { logger.Warning(TC("Clipboard unavailable without a seat/input serial")); return; }
				if (clipboardSource) wl_data_source_destroy(clipboardSource);
				clipboard.assign(text.data(),size_t(text.size()));
				clipboardSource = wl_data_device_manager_create_data_source(dataManager);
				static const wl_data_source_listener listener = {
					[](void*,wl_data_source*,const char*){},
					[](void* data,wl_data_source*,const char*,int32_t fd)
					{
						auto& h = *static_cast<LinuxHost*>(data);
						int flags = fcntl(fd,F_GETFL);
						if (h.clipboardWrites.size() >= 8 || flags < 0 || fcntl(fd,F_SETFL,flags|O_NONBLOCK) < 0) { close(fd); return; }
						h.clipboardWrites.push_back({fd,h.clipboard});
					},
					[](void* data,wl_data_source* source)
					{
						auto& h = *static_cast<LinuxHost*>(data);
						if (h.clipboardSource == source) h.clipboardSource = nullptr;
						wl_data_source_destroy(source);
					}, nullptr,nullptr,nullptr};
				wl_data_source_add_listener(clipboardSource,&listener,this);
				wl_data_source_offer(clipboardSource,"text/plain;charset=utf-8");
				wl_data_source_offer(clipboardSource,"text/plain");
				wl_data_device_set_selection(dataDevice,clipboardSource,serial);
			}
			void Motion(wl_fixed_t x, wl_fixed_t y)
			{
				surfaceX = float(wl_fixed_to_double(x)); surfaceY = float(wl_fixed_to_double(y));
				POINT next{int(surfaceX),int(surfaceY)-TitleHeight};
				if (lastClickValid && (std::abs(next.x-lastClickPoint.x)>4 || std::abs(next.y-lastClickPoint.y)>4)) lastClickValid=false;
				if (view)
				{
					backend->SetCursor(next);
					if (next.x!=point.x || next.y!=point.y) view->EndScrollZoomGesture();
					if (leftDragPending && (std::abs(next.x-dragOrigin.x)>4 || std::abs(next.y-dragOrigin.y)>4))
					{
						leftDragPending=false;dragging=true;lastClickValid=false;
					}
					if (dragging) view->PanView(float(next.x-dragPoint.x),float(next.y-dragPoint.y));
					else if (!view->UpdateTooltipInteraction(next)) { view->UpdateContextMenuHover(next); view->Visualizer::UpdateSelection(next); }
					dragPoint = next;
					view->m_mouseOverWindow = next.y >= 0;
				}
				point = next; dirty = true;
			}
			void PointerButton(u32 eventSerial, u32 time, u32 button, u32 state)
			{
				serial=eventSerial;
				if(!view)return;
				if(state==WL_POINTER_BUTTON_STATE_RELEASED)
				{
					if(button==0x110){leftDragPending=false;view->EndTooltipSelection(point);}
					if(button==0x110 || button==0x112)dragging=false;
					dirty=true;return;
				}
				if(surfaceY<TitleHeight)
				{
					lastClickValid=false;
					if(button==0x110)
					{
						if(surfaceX>=float(width-32))running=false;
						else if(surfaceX>=float(width-64))xdg_toplevel_set_maximized(toplevel);
						else xdg_toplevel_move(toplevel,seat,eventSerial);
					}
					return;
				}
				if(button==0x110 && (surfaceX<5 || surfaceX>=float(width-5) || surfaceY>=float(height-5)))
				{
					lastClickValid=false;
					u32 edge=surfaceY>=float(height-5)?XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM:XDG_TOPLEVEL_RESIZE_EDGE_NONE;
					edge|=surfaceX<5?XDG_TOPLEVEL_RESIZE_EDGE_LEFT:surfaceX>=float(width-5)?XDG_TOPLEVEL_RESIZE_EDGE_RIGHT:0;
					xdg_toplevel_resize(toplevel,seat,eventSerial,edge);return;
				}
				if(button==0x110)
				{
					Visualizer::HitTestResult target;
					auto* context=backend->CreateContext(view->m_clientWidth,view->m_clientHeight);
					view->HitTest(target,*context,point);
					backend->DeleteContext(context);
					bool sameTarget=target.processSelected==lastClickTarget.processSelected && target.processLocation==lastClickTarget.processLocation &&
						target.sessionSelectedIndex==lastClickTarget.sessionSelectedIndex && target.sessionInfoSelected==lastClickTarget.sessionInfoSelected &&
						target.workSelected==lastClickTarget.workSelected && target.workTrack==lastClickTarget.workTrack && target.workIndex==lastClickTarget.workIndex &&
						target.errorsSelected==lastClickTarget.errorsSelected && target.statsSelected==lastClickTarget.statsSelected &&
						target.activeProcessGraphSelected==lastClickTarget.activeProcessGraphSelected;
					bool doubleClick=lastClickValid && u32(time-lastClickTime)<=400 &&
						std::abs(point.x-lastClickPoint.x)<=4 && std::abs(point.y-lastClickPoint.y)<=4 && sameTarget;
					lastClickTime=time;lastClickPoint=point;lastClickTarget=target;lastClickValid=!doubleClick;
					bool consumed=view->Click(point,doubleClick);
					if(consumed)lastClickValid=false;
					leftDragPending=!consumed && !view->m_selectionPinned;
					dragOrigin=dragPoint=point;
				}
				else
				{
					lastClickValid=false;
					if(button==0x112 && !view->m_selectionPinned){dragging=true;dragPoint=point;}
					else if(button==0x111)view->OpenContextMenu(point);
				}
				dirty=true;
			}
			void WheelDistance(u32 axis, wl_fixed_t value)
			{
				if(axis<2)wheel[axis].distance+=wl_fixed_to_double(value);
			}
			void WheelDiscrete(u32 axis, int32_t steps)
			{
				if(axis<2){wheel[axis].discrete+=steps;wheel[axis].hasDiscrete=true;}
			}
			void WheelFrame()
			{
				if(!view){wheel[0]={};wheel[1]={};return;}
				// axis_discrete supplements axis; do not count one detent twice.
				// Zoom/cards take 120-unit detents, plain panning takes UI pixels.
				bool canonical=control || shift || view->m_selectionPinned || view->m_config.ScaleHorizontalWithScrollWheel;
				auto delta=[&](u32 axis)
				{
					auto& a=wheel[axis];
					if(a.hasDiscrete)return -float(a.discrete)*(canonical?120.f:40.f);
					bool mouse=wheelSource==WL_POINTER_AXIS_SOURCE_WHEEL || wheelSource==WL_POINTER_AXIS_SOURCE_WHEEL_TILT;
					return -float(a.distance)*(canonical?12.f:mouse?4.f:1.f);
				};
				float dx=delta(WL_POINTER_AXIS_HORIZONTAL_SCROLL),dy=delta(WL_POINTER_AXIS_VERTICAL_SCROLL);
				if(dx!=0 || dy!=0)
				{
					if(view->HandleScroll(point,dx,dy,control,shift))view->MarkSettingsDirty();
					dirty=true;
				}
				if(wheel[0].stopped || wheel[1].stopped)view->EndScrollZoomGesture();
				wheel[0]={};wheel[1]={};
			}
			void FlushClipboard()
			{
				for (auto it = clipboardWrites.begin(); it != clipboardWrites.end();)
				{
					bool done = false;
					// A slow or abandoned paste target must never block the UI thread.
					while (it->offset < it->text.size())
					{
						ssize_t n = write(it->fd,it->text.data()+it->offset,it->text.size()-it->offset);
						if (n > 0) it->offset += size_t(n);
						else if (n < 0 && errno == EINTR) continue;
						else { done = !(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)); break; }
					}
					if (done || it->offset == it->text.size()) { close(it->fd); it=clipboardWrites.erase(it); }
					else ++it;
				}
			}
			void Key(u32 key)
			{
				if (!view || !keyState) return;
				char text[64] = {};
				xkb_state_key_get_utf8(keyState,key+8,text,sizeof(text));
				view->Key(xkb_state_key_get_one_sym(keyState,key+8),text,control,shift);
				dirty = true;
			}
			void SetupSeat(u32 capabilities)
			{
				if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !pointer)
				{
					pointer = wl_seat_get_pointer(seat);
					static const wl_pointer_listener listener = {
						[](void* data,wl_pointer* p,u32 s,wl_surface*,wl_fixed_t x,wl_fixed_t y)
						{
							auto& h = *static_cast<LinuxHost*>(data); h.serial = s; h.Motion(x,y);
							if (h.cursorTheme)
							{
								auto* c = wl_cursor_theme_get_cursor(h.cursorTheme,"left_ptr");
								if (c && c->image_count)
								{
									auto* image = c->images[0];
									wl_pointer_set_cursor(p,s,h.cursorSurface,int(image->hotspot_x),int(image->hotspot_y));
									wl_surface_attach(h.cursorSurface,wl_cursor_image_get_buffer(image),0,0);
									wl_surface_damage(h.cursorSurface,0,0,INT_MAX,INT_MAX); wl_surface_commit(h.cursorSurface);
								}
							}
						},
						[](void* data,wl_pointer*,u32,wl_surface*)
						{
							auto& h = *static_cast<LinuxHost*>(data);
							h.dragging = h.leftDragPending = h.lastClickValid = false;
							if (h.view) { h.view->EndScrollZoomGesture(); h.view->m_mouseOverWindow=false; if (!h.view->m_selectionPinned) h.view->Unselect(); }
							h.dirty = true;
						},
						[](void* data,wl_pointer*,u32,wl_fixed_t x,wl_fixed_t y){static_cast<LinuxHost*>(data)->Motion(x,y);},
						[](void* data,wl_pointer*,u32 s,u32 time,u32 button,u32 state){static_cast<LinuxHost*>(data)->PointerButton(s,time,button,state);},
						[](void* data,wl_pointer*,u32,u32 axis,wl_fixed_t value)
						{
							static_cast<LinuxHost*>(data)->WheelDistance(axis,value);
						},
						[](void* data,wl_pointer*){static_cast<LinuxHost*>(data)->WheelFrame();},
						[](void* data,wl_pointer*,u32 source){static_cast<LinuxHost*>(data)->wheelSource=source;},
						[](void* data,wl_pointer*,u32,u32 axis){if(axis<2)static_cast<LinuxHost*>(data)->wheel[axis].stopped=true;},
						[](void* data,wl_pointer*,u32 axis,int32_t steps){static_cast<LinuxHost*>(data)->WheelDiscrete(axis,steps);}};
					wl_pointer_add_listener(pointer,&listener,this);
				}
				else if (!(capabilities & WL_SEAT_CAPABILITY_POINTER) && pointer) { wl_pointer_release(pointer); pointer=nullptr; dragging=false; }
				if ((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) && !keyboard)
				{
					keyboard=wl_seat_get_keyboard(seat);
					static const wl_keyboard_listener listener={
						[](void* data,wl_keyboard*,u32 format,int32_t fd,u32 size)
						{
							auto& h=*static_cast<LinuxHost*>(data);
							if(format!=WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || !size || size>16*1024*1024){close(fd);return;}
							void* map=mmap(nullptr,size,PROT_READ,MAP_PRIVATE,fd,0); close(fd);
							if(map==MAP_FAILED)return;
							xkb_keymap* km=nullptr;
							if(static_cast<char*>(map)[size-1]==0) km=xkb_keymap_new_from_string(h.xkbContext,static_cast<char*>(map),XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
							munmap(map,size);
							if(!km)return;
							xkb_state* state=xkb_state_new(km);
							if(!state){xkb_keymap_unref(km);return;}
							if(h.keyState)xkb_state_unref(h.keyState); if(h.keymap)xkb_keymap_unref(h.keymap);
							h.keymap=km; h.keyState=state;
						},
						[](void* data,wl_keyboard*,u32,wl_surface*,wl_array*){static_cast<LinuxHost*>(data)->focused=true;},
						[](void* data,wl_keyboard*,u32,wl_surface*){auto& h=*static_cast<LinuxHost*>(data);h.focused=false;h.repeatKey=0;h.control=h.shift=false;},
						[](void* data,wl_keyboard*,u32 s,u32,u32 key,u32 state)
						{
							auto& h=*static_cast<LinuxHost*>(data);h.serial=s;
							if(state==WL_KEYBOARD_KEY_STATE_PRESSED)
							{
								h.Key(key);
								if(h.keymap && h.repeatRate>0 && xkb_keymap_key_repeats(h.keymap,key+8))
								{h.repeatKey=key+1;h.nextRepeat=Clock::now()+h.repeatDelay;}
							}
							else if(h.repeatKey==key+1)h.repeatKey=0;
						},
						[](void* data,wl_keyboard*,u32,u32 depressed,u32 latched,u32 locked,u32 group)
						{
							auto& h=*static_cast<LinuxHost*>(data);if(!h.keyState)return;
							xkb_state_update_mask(h.keyState,depressed,latched,locked,0,0,group);
							h.control=xkb_state_mod_name_is_active(h.keyState,XKB_MOD_NAME_CTRL,XKB_STATE_MODS_EFFECTIVE)>0;
							h.shift=xkb_state_mod_name_is_active(h.keyState,XKB_MOD_NAME_SHIFT,XKB_STATE_MODS_EFFECTIVE)>0;
						},
						[](void* data,wl_keyboard*,int32_t rate,int32_t delay){auto& h=*static_cast<LinuxHost*>(data);h.repeatRate=std::max(0,rate);h.repeatDelay=std::max(0,delay);}};
					wl_keyboard_add_listener(keyboard,&listener,this);
				}
				else if (!(capabilities & WL_SEAT_CAPABILITY_KEYBOARD) && keyboard) {wl_keyboard_release(keyboard);keyboard=nullptr;repeatKey=0;}
			}
			bool Initialize()
			{
				std::string configPath=SettingsPath();
				if(configPath.empty())return false;
				VisualizerConfig settings(configPath.c_str());
				bool hasSettings=access(configPath.c_str(),F_OK)==0;
				if(hasSettings&&!settings.Load(logger)){Error("Cannot load visualizer settings; leaving the existing profile unchanged");return false;}
				if(!hasSettings&&errno!=ENOENT){Error("Cannot access visualizer settings; check the profile path and permissions");return false;}
				width=normalWidth=int(std::clamp(settings.width,320u,16384u));
				height=normalHeight=int(std::clamp(settings.height,200u,16384u));
				std::string runtimeError;
				if(!libraries.Load(runtimeError)){Error(runtimeError.c_str());return false;}
				display=wl_display_connect(nullptr);
				if(!display){Error("Cannot connect to Wayland. Run in a Wayland desktop or WSLg; check WAYLAND_DISPLAY and XDG_RUNTIME_DIR.");return false;}
				xkbContext=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
				if(!xkbContext){Error("Cannot initialize xkbcommon");return false;}
				registry=wl_display_get_registry(display);
				static const wl_registry_listener registryListener={
					[](void* data,wl_registry* r,u32 name,const char* interface,u32 version)
					{
						auto& h=*static_cast<LinuxHost*>(data);
						if(!std::strcmp(interface,"wl_compositor")) h.compositor=static_cast<wl_compositor*>(wl_registry_bind(r,name,&wl_compositor_interface,std::min(version,4u)));
						else if(!std::strcmp(interface,"wl_shm")) h.shm=static_cast<wl_shm*>(wl_registry_bind(r,name,&wl_shm_interface,1));
						else if(!std::strcmp(interface,"xdg_wm_base")) h.shell=static_cast<xdg_wm_base*>(wl_registry_bind(r,name,&xdg_wm_base_interface,1));
						else if(!std::strcmp(interface,"wp_viewporter")) h.viewporter=static_cast<wp_viewporter*>(wl_registry_bind(r,name,&wp_viewporter_interface,1));
						else if(!std::strcmp(interface,"wp_fractional_scale_manager_v1")) h.scaleManager=static_cast<wp_fractional_scale_manager_v1*>(wl_registry_bind(r,name,&wp_fractional_scale_manager_v1_interface,1));
						else if(!std::strcmp(interface,"wl_data_device_manager") && version>=3) h.dataManager=static_cast<wl_data_device_manager*>(wl_registry_bind(r,name,&wl_data_device_manager_interface,3));
						else if(!std::strcmp(interface,"wl_seat") && !h.seat && version>=5)
						{
							h.seat=static_cast<wl_seat*>(wl_registry_bind(r,name,&wl_seat_interface,5));
							static const wl_seat_listener seatListener={
								[](void* d,wl_seat*,u32 caps){static_cast<LinuxHost*>(d)->SetupSeat(caps);},
								[](void*,wl_seat*,const char*){}};
							wl_seat_add_listener(h.seat,&seatListener,&h);
						}
					},[](void*,wl_registry*,u32){}};
				wl_registry_add_listener(registry,&registryListener,this);
				if(wl_display_roundtrip(display)<0 || !compositor || !shell){Error("Wayland compositor does not provide wl_compositor and xdg-shell");return false;}
				static const xdg_wm_base_listener shellListener={[](void*,xdg_wm_base* s,u32 serial){xdg_wm_base_pong(s,serial);}};
				xdg_wm_base_add_listener(shell,&shellListener,this);
				surface=wl_compositor_create_surface(compositor);
				if(shm){cursorSurface=wl_compositor_create_surface(compositor);cursorTheme=wl_cursor_theme_load(nullptr,24,shm);}
				if(dataManager && seat)
				{
					dataDevice=wl_data_device_manager_get_data_device(dataManager,seat);
					// Clipboard export only for now; do not advertise paste or URI drops.
					static const wl_data_device_listener listener={
						[](void*,wl_data_device*,wl_data_offer* offer){wl_data_offer_destroy(offer);},
						[](void*,wl_data_device*,u32,wl_surface*,wl_fixed_t,wl_fixed_t,wl_data_offer*){},
						[](void*,wl_data_device*){},[](void*,wl_data_device*,u32,wl_fixed_t,wl_fixed_t){},
						[](void*,wl_data_device*){},[](void*,wl_data_device*,wl_data_offer*){}};
					wl_data_device_add_listener(dataDevice,&listener,this);
				}
				if(viewporter) viewport=wp_viewporter_get_viewport(viewporter,surface);
				if(scaleManager && viewport)
				{
					fractionalScale=wp_fractional_scale_manager_v1_get_fractional_scale(scaleManager,surface);
					static const wp_fractional_scale_v1_listener listener={[](void* d,wp_fractional_scale_v1*,u32 value){auto& h=*static_cast<LinuxHost*>(d);h.scale=std::max(1.f/120,float(value)/120);h.Resize();}};
					wp_fractional_scale_v1_add_listener(fractionalScale,&listener,this);
				}
				shellSurface=xdg_wm_base_get_xdg_surface(shell,surface);
				static const xdg_surface_listener surfaceListener={[](void* d,xdg_surface* s,u32 serial){auto& h=*static_cast<LinuxHost*>(d);xdg_surface_ack_configure(s,serial);h.configured=true;h.Resize();}};
				xdg_surface_add_listener(shellSurface,&surfaceListener,this);
				toplevel=xdg_surface_get_toplevel(shellSurface);
				static const xdg_toplevel_listener topListener={
					[](void* d,xdg_toplevel*,int32_t w,int32_t h,wl_array* states)
					{
						auto& host=*static_cast<LinuxHost*>(d);
						host.maximized=false;
						if(states&&states->data)
							for(size_t i=0;i<states->size/sizeof(u32);++i)
							{
								u32 state=static_cast<const u32*>(states->data)[i];
								if(state==1||state==2)host.maximized=true; // xdg_toplevel: maximized/fullscreen
							}
						if(w>0)host.width=w;if(h>0)host.height=h;
						if(!host.maximized){host.normalWidth=host.width;host.normalHeight=host.height;}
					},
					[](void* d,xdg_toplevel*){static_cast<LinuxHost*>(d)->running=false;}};
				xdg_toplevel_add_listener(toplevel,&topListener,this);
				xdg_toplevel_set_title(toplevel,title.c_str());
				xdg_toplevel_set_app_id(toplevel,"com.epicgames.UbaVisualizer");
				xdg_toplevel_set_min_size(toplevel,320,200);
				wl_surface_commit(surface);
				while(!configured && running) if(wl_display_dispatch(display)<0){Error("Wayland disconnected during configure");return false;}
				if(!running)return false;
				eglDisplay=eglGetDisplay(reinterpret_cast<EGLNativeDisplayType>(display));
				EGLint major,minor;
				if(eglDisplay==EGL_NO_DISPLAY || !eglInitialize(eglDisplay,&major,&minor) || !eglBindAPI(EGL_OPENGL_API))
				{Error("EGL/OpenGL initialization failed; check the Linux Mesa/WSLg graphics installation");return false;}
				EGLint attributes[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,0,EGL_NONE};
				EGLConfig config;EGLint count;
				if(!eglChooseConfig(eglDisplay,attributes,&config,1,&count)||!count){Error("No EGL window configuration for OpenGL");return false;}
				EGLint contextAttributes[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,3,EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
				eglContext=eglCreateContext(eglDisplay,config,EGL_NO_CONTEXT,contextAttributes);
				eglWindow=wl_egl_window_create(surface,width,height);
				if(eglContext==EGL_NO_CONTEXT || !eglWindow){Error("OpenGL 3.3 core context creation failed");return false;}
				eglSurface=eglCreateWindowSurface(eglDisplay,config,reinterpret_cast<EGLNativeWindowType>(eglWindow),nullptr);
				if(eglSurface==EGL_NO_SURFACE || !eglMakeCurrent(eglDisplay,eglSurface,eglSurface,eglContext)){Error("Cannot make EGL window current");return false;}
				eglSwapInterval(eglDisplay,1);
				logger.Info(TC("Linux renderer: %s; OpenGL %s"),reinterpret_cast<const char*>(glGetString(GL_RENDERER)),reinterpret_cast<const char*>(glGetString(GL_VERSION)));
				backend=std::make_unique<VisualizerBackendGL>();
				if(!backend->Initialize(options.font.c_str(),scale)){Error(backend->GetError());return false;}
				view=std::make_unique<LinuxView>(settings,logger,*backend,*this);
				view->InitBrushes();view->UpdateDefaultFont();view->UpdateProcessFont();view->UpdateFont(view->m_popupFont,view->m_defaultFont.height,false);
				backend->SetTopInset(TitleHeight);Resize();
				view->m_panelAnimationsAllowed=true;
				if(!options.file.empty()){if(!view->OpenFile(options.file.c_str(),options.replay))return false;}
				else if(!options.named.empty())
				{
					if(options.named.size()>=view->m_newTraceName.capacity){Error("Named trace is too long");return false;}
					view->m_usingNamed=true;view->m_newTraceName.Append(options.named.c_str());
					if(!view->NewTrace(0,false))return false;
				}
				else if(options.listen)
				{
					if(options.channel.size()>=view->m_listenChannel.capacity){Error("Channel name is too long");return false;}
					channel=std::make_unique<TraceChannel>(logger);
					if(!channel->Init(options.channel.c_str())||!channel->StartListening()){Error("Cannot listen on trace channel");return false;}
					view->m_listenChannel.Append(options.channel.c_str());
					view->m_autoScroll=false;
					StringBuffer<> listeningTitle;
					view->PostNewTitle(view->GetTitlePrefix(listeningTitle).Appendf(TC("Listening for live traces on channel '%s'"), options.channel.c_str()));
				}
				dirty=true;
				if(!hasSettings)QueueSettingsSave();
				return true;
			}
			bool Screenshot(const char* path = nullptr)
			{
				int w=int(std::round(float(width)*scale)),h=int(std::round(float(height)*scale));
				std::vector<u8> pixels(size_t(w)*h*3);
				glPixelStorei(GL_PACK_ALIGNMENT,1);glReadPixels(0,0,w,h,GL_RGB,GL_UNSIGNED_BYTE,pixels.data());
				FILE* file=std::fopen(path?path:options.screenshot.c_str(),"wb");if(!file)return false;
				bool ok=std::fprintf(file,"P6\n%d %d\n255\n",w,h)>0;
				for(int y=h-1;y>=0 && ok;--y)ok=std::fwrite(pixels.data()+size_t(y)*w*3,3,size_t(w),file)==size_t(w);
				return std::fclose(file)==0 && ok;
			}
			void RenderView()
			{
				// Match ruler text after UI zoom, without per-hover font allocation.
				if(view->m_popupFont.height!=view->m_defaultFont.height)
					view->UpdateFont(view->m_popupFont,view->m_defaultFont.height,false);
				backend->Paint([&](VisualizerBackend::PaintContext& c,RECT rect)
				{
					c.SetFont(view->m_defaultFont);view->PaintAll(c,rect);
					auto* titleContext=backend->CreateContext(width,height);
					titleContext->FillRect({0,0,width,TitleHeight},backend->CreateSolidBrush(RGB(36,42,50)));
					titleContext->SetFont(view->m_defaultFont);titleContext->SetTextColor(RGB(230,232,236));
					RECT titleClip{8,0,width-72,TitleHeight};
					titleContext->TextInBar(8,{0,0,width,TitleHeight},StringView(title.c_str(),u32(title.size())),&titleClip);
					titleContext->SetPen(backend->CreatePen(RGB(230,232,236)));
					titleContext->Line(width-22,9,width-12,19);titleContext->Line(width-12,9,width-22,19);
					titleContext->SetBrush(nullptr);titleContext->Rectangle(width-53,9,width-43,19);
					backend->DeleteContext(titleContext);
				});
			}
			void Paint()
			{
				RenderView();
				++frames;
				if(options.smokeFrames && frames>=options.smokeFrames && !options.screenshot.empty())
					if(!Screenshot())Error("Cannot write screenshot");
				if(glGetError()!=GL_NO_ERROR)Error("OpenGL rendering error");
				frameCallback=wl_surface_frame(surface);
				static const wl_callback_listener listener={[](void* d,wl_callback* cb,u32){auto& h=*static_cast<LinuxHost*>(d);wl_callback_destroy(cb);h.frameCallback=nullptr;}};
				wl_callback_add_listener(frameCallback,&listener,this);
				if(!eglSwapBuffers(eglDisplay,eglSurface))Error("eglSwapBuffers failed");
				// Some EGL drivers acquire the new-size buffer on swap. Ensure a
				// second frame after resizing, even for an otherwise idle trace.
				dirty=resizeFrame;resizeFrame=false;
				if(options.smokeFrames && frames>=options.smokeFrames)running=false;
			}
			bool RunInteractionTests()
			{
				if(view->m_traceView.sessions.empty())return true;
				auto saved=view->m_config;
				float savedX=view->m_scrollPosX,savedY=view->m_scrollPosY;
				auto restore=MakeGuard([&]()
				{
					view->m_selectionPinned=false;view->ClearTooltipInteraction();view->CloseContextMenu();view->Unselect();
					view->m_config=saved;view->UpdateDefaultFont();view->UpdateProcessFont();view->DirtyBitmaps(true);
					view->m_scrollPosX=savedX;view->m_scrollPosY=savedY;
					view->m_processReport.rows.clear();
					view->m_zoomFeedbackText.clear();view->m_zoomFeedbackUntil=0;view->EndScrollZoomGesture();
					leftDragPending=dragging=lastClickValid=false;control=shift=false;
					wheel[0]={};wheel[1]={};wheelSource=WL_POINTER_AXIS_SOURCE_WHEEL;
				});
				auto require=[&](bool ok,const char* reason){if(!ok)Error(reason);return ok;};
				auto move=[&](POINT p){Motion(wl_fixed_from_int(p.x),wl_fixed_from_int(p.y+TitleHeight));};
				auto click=[&](u32 time)
				{
					PointerButton(serial,time,0x110,WL_POINTER_BUTTON_STATE_PRESSED);
					PointerButton(serial,time+10,0x110,WL_POINTER_BUTTON_STATE_RELEASED);
				};
				auto capture=[&](const char* suffix)
				{
					if(options.screenshot.empty())return true;
					std::string path=options.screenshot.substr(0,options.screenshot.find_last_of('.'))+suffix+".ppm";
					return require(Screenshot(path.c_str()),"Interaction regression screenshot failed");
				};
				view->m_selectionPinned=false;view->ClearTooltipInteraction();view->Unselect();
				view->m_config.ActiveWorkView=false;view->m_config.boxHeight=14;view->m_config.tooltipFontSize=13;
				view->UpdateProcessFont();view->UpdateTooltipFonts();view->m_scrollPosY=0;
				RenderView();
				auto findProcess=[&](POINT& result)
				{
					auto* c=backend->CreateContext(view->m_clientWidth,view->m_clientHeight);
					auto cleanup=MakeGuard([&](){backend->DeleteContext(c);});
					for(int y=view->GetSummaryHeight()+1;y<view->GetTimelineTop()-10;++y)
						for(int x=view->m_progressRectLeft+8;x<width-40;x+=32)
						{
							Visualizer::HitTestResult hit;view->HitTest(hit,*c,{x,y});
							if(hit.processSelected && hit.section==2){result={x,y};return true;}
						}
					return false;
				};
				POINT process;
				if(!require(findProcess(process),"Interaction regression requires a visible process fixture"))return false;
				move(process);click(1000);RenderView();
				if(!require(!view->m_selectionPinned,"Single click must not pin process details"))return false;
				click(1150);RenderView();
				if(!require(view->m_selectionPinned&&view->m_processSelected,"Double click must pin process details"))return false;
				RECT details=view->m_tooltipDetailsRect;
				if(!require(details.right>details.left,"Pinned process must expose the Details control"))return false;
				bool expanded=view->m_config.ProcessTooltipDetailsExpanded;
				move({(details.left+details.right)/2,(details.top+details.bottom)/2});click(2000);RenderView();
				if(!require(view->m_selectionPinned&&view->m_config.ProcessTooltipDetailsExpanded!=expanded,
					"Pinned card must not swallow Details clicks"))return false;
				if(!capture("-details"))return false;
				control=true;
				u32 tooltipSize=view->m_config.tooltipFontSize;
				WheelDistance(WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(-10));WheelDiscrete(WL_POINTER_AXIS_VERTICAL_SCROLL,-1);WheelFrame();
				if(!require(view->m_config.tooltipFontSize==tooltipSize+1,"Ctrl-wheel must zoom pinned text by one detent"))return false;
				control=false;view->Key(XKB_KEY_Escape,"",false,false);RenderView();
				if(!require(findProcess(process),"Process fixture missing after dismissing details"))return false;
				move(process);view->EndScrollZoomGesture();control=true;
				u32 boxHeight=view->m_config.boxHeight;
				WheelDistance(WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(-10));WheelDiscrete(WL_POINTER_AXIS_VERTICAL_SCROLL,-1);
				wheel[WL_POINTER_AXIS_VERTICAL_SCROLL].stopped=true;WheelFrame();
				if(!require(view->m_config.boxHeight==boxHeight+1,"Ctrl-wheel axis/discrete/frame must count one zoom step, not zero or two"))return false;
				wheelSource=WL_POINTER_AXIS_SOURCE_FINGER;
				boxHeight=view->m_config.boxHeight;
				WheelDistance(WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(-5));WheelFrame();
				if(!require(view->m_config.boxHeight==boxHeight,"Partial touchpad zoom must accumulate"))return false;
				WheelDistance(WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(-5));WheelFrame();
				if(!require(view->m_config.boxHeight==boxHeight+1,"Accumulated touchpad zoom must reach one step"))return false;
				control=false;wheelSource=WL_POINTER_AXIS_SOURCE_WHEEL;view->EndScrollZoomGesture();RenderView();
				if(!require(findProcess(process),"Process fixture missing for drag test"))return false;
				move(process);PointerButton(serial,3000,0x110,WL_POINTER_BUTTON_STATE_PRESSED);
				move({process.x+12,process.y});
				PointerButton(serial,3020,0x110,WL_POINTER_BUTTON_STATE_RELEASED);
				click(3100);
				if(!require(!view->m_selectionPinned,"A drag must cancel the double-click candidate"))return false;
				view->m_scrollPosX=savedX;view->m_scrollPosY=0;lastClickValid=false;RenderView();
				move({20,view->GetSummaryHeight()/2});control=true;view->EndScrollZoomGesture();
				u32 uiSize=view->m_config.fontSize;
				WheelDistance(WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(-10));WheelDiscrete(WL_POINTER_AXIS_VERTICAL_SCROLL,-1);WheelFrame();
				control=false;view->EndScrollZoomGesture();RenderView();
				if(!require(view->m_config.fontSize==uiSize+1&&view->m_popupFont.height==view->m_defaultFont.height,
					"Ctrl-wheel UI zoom must also update the timeline readout font"))return false;
				// Reproduce a long helper name next to the external-link button.
				if(view->m_traceView.sessions.size()>1 && view->GetSessionLink(1).count)
				{
					auto name=view->m_traceView.sessions[1].name;
					auto restoreName=MakeGuard([&](){view->m_traceView.sessions[1].name=name;});
					view->m_traceView.sessions[1].name=TC("helper-04-14-129-with-a-very-long-name-next-to-the-link-button");
					RenderView();
					RECT baseInfo=view->GetSessionInfoRect(0);
					int top=-1;
					auto* c=backend->CreateContext(view->m_clientWidth,view->m_clientHeight);
					for(int y=0;y<view->GetTimelineTop();++y)
					{
						Visualizer::HitTestResult hit;view->HitTest(hit,*c,{baseInfo.left+2,y});
						if(hit.sessionInfoSelected && hit.sessionSelectedIndex==1){top=y-baseInfo.top;break;}
					}
					backend->DeleteContext(c);
					if(!require(top>=0,"Linked helper header must be visible"))return false;
					RECT link=view->GetSessionLinkRect(1,top),info=view->GetSessionInfoRect(top);
					auto pixel=[&](POINT p)
					{
						u8 rgb[3]={};EGLint physicalHeight=0;eglQuerySurface(eglDisplay,eglSurface,EGL_HEIGHT,&physicalHeight);
						glPixelStorei(GL_PACK_ALIGNMENT,1);
						glReadPixels(int(float(p.x)*scale),physicalHeight-1-int(float(p.y+TitleHeight)*scale),1,1,GL_RGB,GL_UNSIGNED_BYTE,rgb);
						return RGB(rgb[0],rgb[1],rgb[2]);
					};
					move({(info.left+info.right)/2,(info.top+info.bottom)/2});RenderView();
					COLORREF infoHighlight=pixel({info.left+1,info.top+1});
					COLORREF linkIdle=pixel({link.left+1,link.top+1});
					move({(link.left+link.right)/2,(link.top+link.bottom)/2});RenderView();
					if(!require(view->m_sessionSelectedIndex==1&&!view->m_hyperLinkSelected.empty()&&!view->m_sessionInfoSelected,
						"Link hover must select the link, not Info or collapse"))return false;
					if(!require(pixel({link.left+1,link.top+1})==infoHighlight && infoHighlight!=linkIdle,
						"Link and Info must use the same hover highlight"))return false;
					if(!capture("-link"))return false;
				}
				move({width/2,view->GetTimelineTop()+2});RenderView();
				if(!require(view->m_popupFont.height==view->m_defaultFont.height,"Timeline readout font must match ruler/UI text"))return false;
				auto popupHandle=view->m_popupFont.handle;
				RenderView();
				if(!require(popupHandle==view->m_popupFont.handle,"Hover must reuse the readout font"))return false;
				if(!capture("-timeline"))return false;
				if(!require(view->m_timelineSelected!=0,"Timeline hover must select a real readout"))return false;
				view->OpenMenu(VisualizerMenuKind::Options,{width-280,view->GetSummaryHeight()});RenderView();
				bool shortcut=false;
				for(auto& row:view->m_contextMenuRows)
					for(u32 i=0;i<row.text.size();++i)if(row.text[i]=='\t')shortcut=true;
				if(!require(shortcut,"Menu regression must include a tab-separated keyboard shortcut"))return false;
				if(!capture("-menu"))return false;
				logger.Info(TC("PASS: native double-click, drag cancellation, pinned Details, Ctrl-wheel, touchpad, link hover and timeline font"));
				return true;
			}
			bool RunSettingsTest()
			{
				auto require=[&](bool ok,const char* reason){if(!ok)Error(reason);return ok;};
				auto clickMenu=[&](u32 command)
				{
					view->OpenMenu(VisualizerMenuKind::Options,{30,40});
					RenderView();
					for(auto& row:view->m_contextMenuRows)
						if(row.command==command&&row.enabled)
						{
							POINT p{(row.rect.left+row.rect.right)/2,(row.rect.top+row.rect.bottom)/2};
							return view->HandleContextMenuClick(p);
						}
					return false;
				};
				auto& c=view->m_config;
				const auto& phase=options.settingsTest;
				if(phase=="write")
				{
					if(!require(!c.ScaleHorizontalWithScrollWheel&&c.AutoSaveSettings,"Settings write test requires a fresh profile"))return false;
					if(!require(clickMenu(Popup_ScaleHorizontalWithScrollWheel)&&c.ScaleHorizontalWithScrollWheel,
						"Wheel zoom menu item must toggle its actual setting"))return false;
					view->OpenMenu(VisualizerMenuKind::Options,{30,40});
					bool checked=false;
					for(auto& row:view->m_contextMenuRows)
						if(row.command==Popup_ScaleHorizontalWithScrollWheel)checked=row.checked;
					view->CloseContextMenu(false);
					if(!require(checked,"Wheel zoom checkbox must remain checked when reopening Options"))return false;
					POINT anchor{width/2,view->GetSummaryHeight()+50};
					Motion(wl_fixed_from_int(anchor.x),wl_fixed_from_int(anchor.y+TitleHeight));
					control=shift=false;view->EndScrollZoomGesture();
					float oldScale=c.horizontalScaleValue,oldY=view->m_scrollPosY;
					WheelDistance(WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(-10));
					WheelDiscrete(WL_POINTER_AXIS_VERTICAL_SCROLL,-1);WheelFrame();
					if(!require(c.horizontalScaleValue>oldScale&&view->m_scrollPosY==oldY,
						"Enabled wheel setting must zoom horizontally without modifier keys"))return false;
					if(!require(clickMenu(Popup_DarkMode)&&!c.DarkMode,"Theme setting must be actionable"))return false;
					c.fontSize=16;c.tooltipFontSize=15;c.menuFontSize=14;c.boxHeight=10;c.graphHeight=80;
					c.ProcessTooltipDetailsExpanded=true;
					view->UpdateDefaultFont();view->UpdateProcessFont();view->DirtyBitmaps(true);
					width=normalWidth=1180;height=normalHeight=760;maximized=false;Resize();
					view->MarkSettingsDirty();
					view->m_zoomFeedbackText.clear();view->m_zoomFeedbackUntil=0;
					logger.Info(TC("Settings regression: waiting for the normal idle-save timer"));
					return true;
				}
				if(phase=="disable")
				{
					if(!require(c.AutoSaveSettings&&c.ScaleHorizontalWithScrollWheel&&!c.DarkMode,"Disable test must load the previous saved profile"))return false;
					if(!require(clickMenu(Popup_AutoSaveSettings)&&!c.AutoSaveSettings,"Remember setting must toggle off"))return false;
					if(!require(clickMenu(Popup_ScaleHorizontalWithScrollWheel)&&!c.ScaleHorizontalWithScrollWheel&&
						clickMenu(Popup_DarkMode)&&c.DarkMode,"Unsaved edits must still affect the current window"))return false;
					return true;
				}
				if(phase=="manual")
				{
					if(!require(!c.AutoSaveSettings&&c.ScaleHorizontalWithScrollWheel&&!c.DarkMode,"Disabled autosave must not have stored subsequent edits"))return false;
					if(!require(clickMenu(Popup_ScaleHorizontalWithScrollWheel)&&clickMenu(Popup_DarkMode)&&
						clickMenu(Popup_SaveSettings)&&settingsSaveCount!=0,"Save settings now must work with autosave disabled"))return false;
					return true;
				}
				if(phase=="close")
				{
					if(!require(!c.AutoSaveSettings&&!c.ScaleHorizontalWithScrollWheel&&c.DarkMode,
						"Close test must load the manually saved profile"))return false;
					if(!require(clickMenu(Popup_AutoSaveSettings)&&c.AutoSaveSettings&&
						clickMenu(Popup_ScaleHorizontalWithScrollWheel)&&c.ScaleHorizontalWithScrollWheel&&
						clickMenu(Popup_Quit)&&!running,"Quit must flush pending preference edits before the debounce timer"))return false;
					return true;
				}
				bool manual=phase=="read-manual";
				bool closed=phase=="read-close";
				bool expectedRemember=phase=="read"||closed;
				if(!require(c.AutoSaveSettings==expectedRemember&&c.ScaleHorizontalWithScrollWheel==!manual&&c.DarkMode==(manual||closed),
					"Preferences were not restored correctly in the fresh process"))return false;
				if(!require(c.fontSize==16&&c.tooltipFontSize==15&&c.menuFontSize==14&&c.boxHeight==10&&c.graphHeight==80&&c.ProcessTooltipDetailsExpanded,
					"Font, graph, process and detail preferences were not restored"))return false;
				if(!require(c.width==1180&&c.height==760&&width==1180&&height==760,
					"Saved window size must be applied before creating the native window"))return false;
				Motion(wl_fixed_from_int(width/2),wl_fixed_from_int(view->GetSummaryHeight()+50+TitleHeight));
				control=shift=false;view->EndScrollZoomGesture();
				float restoredScale=c.horizontalScaleValue;
				WheelDistance(WL_POINTER_AXIS_VERTICAL_SCROLL,wl_fixed_from_int(-10));
				WheelDiscrete(WL_POINTER_AXIS_VERTICAL_SCROLL,-1);WheelFrame();
				if(!require(c.ScaleHorizontalWithScrollWheel?c.horizontalScaleValue>restoredScale:c.horizontalScaleValue==restoredScale,
					"Restored wheel preference must control real unmodified wheel behavior"))return false;
				logger.Info(TC("PASS: fresh-process settings restore (%s)"),phase.c_str());
				return true;
			}
			int Run()
			{
				if(!Initialize())return 1;
				if(options.liveTest) liveTest = std::make_unique<LinuxLiveTraceTest>(options.channel.c_str());
				if(!options.settingsTest.empty()&&!RunSettingsTest())return 1;
				if(options.selfTest)
				{
					if(!backend->RunRegressionTests()){Error(backend->GetError());return 1;}
					float oldScale=scale;
					if(viewport)
					{
						scale=1.5f;Resize();
						if(!backend->RunRegressionTests()){Error(backend->GetError());return 1;}
						scale=oldScale;Resize();
					}
					view->m_filterString.clear();
					view->Key(XKB_KEY_e,"\xc3\xa9",false,false);
					if(view->m_filterString.size()!=2){Error("Regression: UTF-8 filter input");return 1;}
					view->Key(XKB_KEY_BackSpace,"",false,false);
					if(!view->m_filterString.empty()){Error("Regression: UTF-8 backspace");return 1;}
					view->ShowHelp();view->Key(XKB_KEY_Escape,"",false,false);
					if(view->m_helpVisible){Error("Regression: help dismissal");return 1;}
					if(!RunInteractionTests())return 1;
					logger.Info(TC("Linux regressions passed: nested clips, cached-label translation, UTF-8, font metrics, DPI and help"));
				}
				auto nextUpdate=Clock::now();
				while(running)
				{
					if(wl_display_dispatch_pending(display)<0){Error("Wayland disconnected");break;}
					FlushClipboard();
					auto now=Clock::now();
					if(settingsSaveAt&&now>=settingsSaveAt)
					{
						bool saved=SaveSettings(false);
						if(options.settingsTest=="write")
						{
							if(!saved){Error("Settings regression: automatic save failed");break;}
							if(settingsSaveCount){logger.Info(TC("PASS: idle automatic settings save"));running=false;}
						}
					}
					if(now>=nextUpdate)
					{
						if(channel)
						{
							Vector<TString> names;
							if(channel->ReadAll(names))
							{
								// The Linux host and trace discovery run on this one UI thread.
								view->m_activeTraces=std::move(names);
								dirty=view->RefreshTraceTabs(true)||dirty;
							}
						}
						if(!view->m_traceView.finished && (!view->m_fileName.IsEmpty()||view->m_usingNamed))
							dirty=view->UpdateTrace()||dirty;
						if(liveTest)
						{
							if(!liveTest->Tick(*view,logger,liveTestFinished)){Error("Live trace regression failed");break;}
							dirty=true;
						}
						nextUpdate=now+100;
					}
					if(repeatKey && now>=nextRepeat)
					{Key(repeatKey-1);nextRepeat=now+std::max(1,1000/std::max(1,repeatRate));}
					dirty=view->AdvancePanelAnimation(GetTime())||dirty;
					dirty=view->AdvanceZoomFeedback(GetTime())||dirty;
					if((dirty||options.smokeFrames) && !frameCallback)
					{
						Paint();
						if(liveTestFinished) running=false;
					}
					if(!running)break;
					// Pair prepare/read/cancel even on poll errors. A static completed
					// trace blocks until input, rather than running an idle paint loop.
					while(wl_display_prepare_read(display)!=0)
						if(wl_display_dispatch_pending(display)<0){Error("Wayland dispatch failed");break;}
					if(!running)break;
					int flush=wl_display_flush(display);
					if(flush<0 && errno!=EAGAIN){wl_display_cancel_read(display);Error("Wayland flush failed");break;}
					int wait=-1;
					now=Clock::now();
					if(channel || (!view->m_paused && !view->m_traceView.finished && (view->m_usingNamed||!view->m_fileName.IsEmpty())))
						wait=std::max(0,int(nextUpdate-now));
					if(view->WantsPanelMotion()||view->WantsZoomFeedback())wait=wait<0?16:std::min(wait,16);
					if(repeatKey){int r=std::max(0,int(nextRepeat-now));wait=wait<0?r:std::min(wait,r);}
					if(settingsSaveAt){int s=std::max(0,int(settingsSaveAt-now));wait=wait<0?s:std::min(wait,s);}
					std::vector<pollfd> fds{{wl_display_get_fd(display),short(POLLIN|(flush<0?POLLOUT:0)),0}};
					for (auto& write : clipboardWrites) fds.push_back({write.fd,POLLOUT,0});
					int ready=poll(fds.data(),fds.size(),wait);
					auto fd=fds[0];
					if(ready>0 && (fd.revents&POLLIN))
					{if(wl_display_read_events(display)<0){Error("Wayland read failed");break;}}
					else wl_display_cancel_read(display);
					if((ready<0 && errno!=EINTR)||(ready>0&&(fd.revents&(POLLERR|POLLHUP|POLLNVAL)))){Error("Wayland connection lost");break;}
				}
				if(view->m_config.AutoSaveSettings&&settingsDirty)
					if(!SaveSettings(false))failed=true;
				logger.Info(TC("Linux visualizer rendered %u frames"),frames);
				return failed?1:0;
			}
		};

		LinuxView::LinuxView(VisualizerConfig& config,Logger& logger,VisualizerBackendGL& backend,LinuxHost& h)
			: Visualizer(config,logger,backend),host(h)
		{
			m_clientWidth=h.width;m_clientHeight=h.height-LinuxHost::TitleHeight;m_startTime=GetTime();
			std::memset(m_activeProcessCountHistory,0,sizeof(m_activeProcessCountHistory));
		}
		void LinuxView::Redraw(bool){host.dirty=true;}
		void LinuxView::UpdateScrollbars(bool redraw)
		{
			m_scrollPosY=std::clamp(m_scrollPosY,-float(std::max(0,m_contentHeight-m_clientHeight)),0.f);
			m_scrollPosX=std::clamp(m_scrollPosX,-float(std::max(0,m_contentWidth-m_clientWidth)),0.f);
			if(redraw)Redraw(false);
		}
		void LinuxView::PostNewTitle(const StringView& title){host.SetTitle(title);}
		bool LinuxView::HasFocus()const{return host.focused;}
		bool LinuxView::UpdateSelection(){return m_mouseOverWindow && Visualizer::UpdateSelection(host.point);}
		void LinuxView::SchedulePanelAnimation(bool){host.dirty=true;}
		void LinuxView::CopyTextToClipboard(const TString& text){host.SetClipboard(text);}
		void LinuxView::MarkSettingsDirty(){host.QueueSettingsSave();}
		void LinuxView::PaintEmptyScreen(PaintContext& c)
		{
			StringBuffer<> lines[2];
			lines[0].Append(m_listenChannel.count?TC("Listening for Linux UBA traces"):TC("No trace loaded"));
			lines[1].Append(TC("Open a trace with -file=/path/build.uba"));
			c.SetFont(m_popupFont);DrawCenteredText(c,lines,2,nullptr);
		}
		void LinuxView::ExecutePlatformMenuCommand(u32 command)
		{
			if(command>=Popup_TraceFirst && command-Popup_TraceFirst<m_traceMenuKeys.size())
			{ActivateTraceTab(m_traceMenuKeys[command-Popup_TraceFirst]);Redraw(false);return;}
			bool fonts=false;
			switch(command)
			{
			case Popup_Quit: host.running=false;return;
			case Popup_SaveSettings: host.SaveSettings(true,true);return;
			case Popup_AutoSaveSettings:
				m_config.AutoSaveSettings=!m_config.AutoSaveSettings;
				MarkSettingsDirty();
				// Persist the checkbox itself, including turning remembering off.
				// Subsequent changes are then left unsaved unless explicitly saved.
				host.SaveSettings(true,true);Redraw(false);return;
			case Popup_Replay: NewTrace(1,false);return;
			case Popup_Play: SetPlaybackPaused(false);Redraw(false);return;
			case Popup_Pause: SetPlaybackPaused(true);Redraw(false);return;
			case Popup_JumpToEnd: NewTrace(0,false);return;
			case Popup_PinTrace: ToggleTracePin(m_currentTraceKey);return;
			case Popup_PinDetails:
				m_selectionPinned=true;m_tooltipAnchor=host.point;m_tooltipScroll=0;Redraw(false);return;
			case Popup_CopySessionInfo: CopyTextToClipboard(GetSelectedSessionInfo());return;
			case Popup_CopyProcessInfo: CopyTextToClipboard(GetSelectedProcessInfo());return;
			case Popup_CopyProcessLog: CopyTextToClipboard(GetSelectedProcessLog());return;
			case Popup_CopyProcessBreadcrumbs: CopyTextToClipboard(GetSelectedProcessBreadcrumbs());return;
			case Popup_CopyWorkInfo: CopyTextToClipboard(GetSelectedWorkInfo());return;
			case Popup_Help: ShowHelp();return;
			case Popup_ExpandAll: SetAllSessionsCollapsed(false);return;
			case Popup_CollapseAll: SetAllSessionsCollapsed(true);return;
			case Popup_ToggleSession: ToggleSession(m_sessionSelectedIndex);return;
			case Popup_Overview: case Popup_MinimalPanel:
				SetActiveWorkView(command==Popup_MinimalPanel);break;
			case Popup_AnimatePanel:
				m_config.AnimateActiveWork=!m_config.AnimateActiveWork;
				SyncActiveWorkView(GetTime(),false);SchedulePanelAnimation(false);break;
			case Popup_CollapseNewHelpers: SetCollapseNewHelpers(!m_config.CollapseNewHelpers);break;
			case Popup_AutoScaleHorizontal:
				SetAutoScaleHorizontal(!m_config.AutoScaleHorizontal,true);
				if(m_config.AutoScaleHorizontal){m_autoScroll=true;UpdateAutoscroll();}
				break;
			case Popup_CompactView:
				if(IsActiveWorkView()){SetActiveWorkView(false);m_config.CompactView=true;}
				else m_config.CompactView=!m_config.CompactView;
				fonts=true;break;
			case Popup_DarkMode: m_config.DarkMode=!m_config.DarkMode;InitBrushes();fonts=true;break;
			case Popup_IncreaseFontSize: case Popup_DecreaseFontSize:
				m_config.fontSize=u32(std::clamp(int(m_config.fontSize)+(command==Popup_IncreaseFontSize?1:-1),8,30));
				fonts=true;break;
			case Popup_GraphCompact: SetGraphHeight(24);break;
			case Popup_GraphMedium: SetGraphHeight(48);break;
			case Popup_GraphLarge: SetGraphHeight(96);break;
			case Popup_GraphTall: SetGraphHeight(192);break;
			default:
				bool handled=true;
				switch(command)
				{
				#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) case u32(Popup_LayerFirst)+u32(VisualizerFlag_##name): m_config.show##name=!m_config.show##name;break;
				UBA_VISUALIZER_FLAGS1
				#undef UBA_VISUALIZER_FLAG
				#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) case Popup_##name: m_config.name=!m_config.name;break;
				UBA_VISUALIZER_FLAGS2
				#undef UBA_VISUALIZER_FLAG
				default:handled=false;break;
				}
				if(!handled)
				{
					m_tooltipActionStatus=TC("This file/platform action is not available in the Linux preview.");
					m_logger.Warning(TC("%s"),m_tooltipActionStatus.c_str());Redraw(false);return;
				}
				break;
			}
			EndScrollZoomGesture();
			if(fonts){UpdateDefaultFont();UpdateProcessFont();}
			DirtyBitmaps(true);RecalculateLayout();MarkSettingsDirty();Redraw(false);
		}
		bool LinuxView::OpenFile(const char* path,u32 replay)
		{
			if(std::strlen(path)>=m_fileName.capacity){host.Error("Trace path is too long");return false;}
			m_fileName.Clear().Append(path);m_usingNamed=false;
			if(!NewTrace(replay,false)){host.Error("Cannot open trace file");return false;}
			return true;
		}
		bool LinuxView::Click(POINT p, bool doubleClick)
		{
			if(m_contextMenuOpen){HandleContextMenuClick(p);return true;}
			// Specific controls and text selection precede the pinned-card
			// catch-all, which consumes every remaining click inside the card.
			if(HandleTooltipDetailsClick(p)||BeginTooltipSelection(p,host.shift)||HandlePinnedTooltipClick(p))return true;
			if(m_selectionPinned){m_selectionPinned=false;ClearTooltipInteraction();Unselect();}
			Visualizer::UpdateSelection(p);
			if(HandleTraceControl())return true;
			if(m_buttonSelected==Button_Help){ShowHelp();return true;}
			if(m_buttonSelected==Button_Layers){OpenMenu(VisualizerMenuKind::View,p);return true;}
			if(m_buttonSelected==Button_Options){OpenMenu(VisualizerMenuKind::Options,p);return true;}
			if(p.x>=m_filterCompactRect.left&&p.x<m_filterCompactRect.right&&p.y>=m_filterCompactRect.top&&p.y<m_filterCompactRect.bottom)
			{ToggleFilterCompactView();return true;}
			if(m_sessionCollapseSelected){ToggleSession(m_sessionSelectedIndex);return true;}
			if(m_timelineSelected!=0){Seek(MsToTime(u64(std::max(0.f,m_timelineSelected)*1000)));return true;}
			if(doubleClick && (m_processSelected||m_workSelected||m_sessionInfoSelected||m_errorsSelected||m_statsSelected||m_activeProcessGraphSelected))
			{m_selectionPinned=true;m_tooltipAnchor=p;m_tooltipScroll=0;Redraw(false);return true;}
			Redraw(false);
			return false;
		}
		void LinuxView::Key(xkb_keysym_t key,const char* text,bool control,bool shift)
		{
			if(key==XKB_KEY_Escape)
			{
				if(m_contextMenuOpen)CloseContextMenu();
				else if(m_selectionPinned||m_helpVisible||m_buildStatsVisible){m_selectionPinned=false;m_helpVisible=false;m_buildStatsVisible=false;ClearTooltipInteraction();Unselect();}
				else if(!m_filterString.empty()){m_filterString.clear();FilterChanged();}
			}
			else if(key==XKB_KEY_F1)ShowHelp();
			else if(control&&(key==XKB_KEY_c||key==XKB_KEY_C))CopyTextToClipboard(GetTooltipCopyText(false));
			else if(control&&(key==XKB_KEY_a||key==XKB_KEY_A))SelectAllTooltipText();
			else if(control&&key==XKB_KEY_Tab){SetActiveWorkView(!IsActiveWorkView());MarkSettingsDirty();}
			else if(control&&(key==XKB_KEY_l||key==XKB_KEY_L))OpenMenu(VisualizerMenuKind::View,{20,20});
			else if(key==XKB_KEY_space&&m_filterString.empty())SetPlaybackPaused(!m_paused);
			else if(key==XKB_KEY_BackSpace&&!m_filterString.empty())
			{
				size_t pos=m_filterString.size()-1;
				while(pos && (u8(m_filterString[pos])&0xc0)==0x80)--pos;
				m_filterString.resize(pos);FilterChanged();
			}
			else if(key==XKB_KEY_Up||key==XKB_KEY_Down)HandleScroll(host.point,0,key==XKB_KEY_Up?40.f:-40.f,control,shift);
			else if(key==XKB_KEY_Page_Up||key==XKB_KEY_Page_Down)HandleScroll(host.point,0,key==XKB_KEY_Page_Up?float(m_clientHeight)*.8f:-float(m_clientHeight)*.8f,false,false);
			else if(!control&&*text&&u8(*text)>=32&&m_filterString.size()+std::strlen(text)<=4096){m_filterString+=text;FilterChanged();}
			Redraw(false);
		}
	}
	int RunVisualizerLinux(const VisualizerLinuxOptions& options)
	{
		std::signal(SIGPIPE,SIG_IGN); // A clipboard reader may close its pipe early.
		LinuxHost host(options);
		return host.Run();
	}
}
