#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string_view>

#include "animations.h"
#include "desktop_preferences.h"
#include "input.h"
#include "renderer.h"
#include "settings_dialog.h"
#include "startup.h"

namespace {
    constexpr wchar_t WindowClass[] = L"LittleHippoNativeV2";
    constexpr wchar_t WindowTitle[] = L"Little Hippo V2";
    constexpr UINT_PTR AnimationTimer = 1;
    constexpr UINT_PTR ClickTimer = 2;
    constexpr UINT_PTR DragPauseTimer = 3;
    constexpr UINT TrayMessage = WM_APP + 1;
    constexpr UINT ActivateMessage = WM_APP + 2;
    constexpr UINT SettingsDpiMessage = WM_APP + 3;
    constexpr UINT TrayId = 1;
    constexpr unsigned DragPause = 190;
    constexpr UINT SizeInputLimit = 32;

    enum class Motion { Idle, Working, Action, Drag, LyingDown, Sleeping, Waking };
    enum class Click { Single, Double, Wave, Showcase, Wake };
    enum Command { MenuGreeting = 101, MenuJump, MenuStretch, MenuRub, MenuSleep,
                   MenuShowcase, MenuControls, MenuStartup, MenuExit, MenuSettings, MenuVisibility, MenuResetPosition,
                   MenuWave, MenuRoll, MenuClasp, MenuWork, MenuReview, MenuLookAround, MenuWalkLeft, MenuWalkRight,
                   MenuWorkMode, MenuTyping };

    constexpr auto Roll = std::array{Clip{Moves::roll}};
    constexpr auto Clasp = std::array{Clip{Moves::clasp}};
    constexpr auto Work = std::array{Clip{Moves::work}};
    constexpr auto Review = std::array{Clip{Moves::check}};
    constexpr auto LookAround = std::array{Clip{Moves::lookA}, Clip{Moves::lookB}};

    struct MoveItem {
        UINT command;
        PCWSTR text;
        Playlist playlist;
    };

    constexpr MoveItem MoveItems[] = {
        {MenuGreeting, L"Greet and Roll  (Click or Enter)", Moves::Greet},
        {MenuWave, L"Wave  (Shift + click)", Moves::Wave},
        {MenuRoll, L"Roll", Roll},
        {MenuJump, L"Jump  (Double-click or Space)", Moves::Jump},
        {MenuRub, L"Rub Belly  (Brush left and right)", Moves::Rub},
        {MenuStretch, L"Stretch  (Swipe up)", Moves::Stretch},
        {MenuSleep, L"Sleep or Wake  (Right-click)", {}},
        {},
        {MenuClasp, L"Clasp Paws", Clasp},
        {MenuWork, L"Focused Work", Work},
        {MenuTyping, L"Preview Typing", Moves::Typing},
        {MenuReview, L"Review", Review},
        {MenuLookAround, L"Look Around", LookAround},
        {MenuWalkLeft, L"Preview Walking Left  (Drag left)", Moves::Left},
        {MenuWalkRight, L"Preview Walking Right  (Drag right)", Moves::Right},
    };

    POINT Position(LPARAM parameter) { return {GET_X_LPARAM(parameter), GET_Y_LPARAM(parameter)}; }

    bool MonitorWorkArea(HMONITOR monitor, RECT& workArea) {
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info)) return false;
        workArea = info.rcWork;
        return true;
    }

    POINT DefaultOrigin(SIZE size, const RECT& workArea, UINT dpi) {
        const auto margin = MulDiv(24, dpi, 96);
        return PetSize::ClampOrigin({workArea.right - size.cx - margin, workArea.bottom - size.cy - margin},
            size, workArea);
    }

    class PetWindow {
    public:
        explicit PetWindow(HINSTANCE instance) : instance_(instance), renderer_(instance) {}

        bool Open() {
            WNDCLASSEXW windowClass{};
            windowClass.cbSize = sizeof(windowClass);
            windowClass.style = CS_DBLCLKS;
            windowClass.lpfnWndProc = WindowProcedure;
            windowClass.hInstance = instance_;
            windowClass.hCursor = LoadCursorW(nullptr, IDC_HAND);
            windowClass.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(1));
            trayIcon_ = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(1), IMAGE_ICON,
                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
            if (!trayIcon_) trayIcon_ = windowClass.hIcon;
            windowClass.hIconSm = trayIcon_;
            windowClass.lpszClassName = WindowClass;
            taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
            if (!RegisterClassExW(&windowClass)) return false;

            sizeScale_ = PetSize::ReadPreference();
            keepOnTop_ = DesktopPreferences::ReadFlag(DesktopPreferences::KeepOnTop, true);
            mouseGestures_ = DesktopPreferences::ReadFlag(DesktopPreferences::MouseGestures, true);
            pauseIdleMotion_ = DesktopPreferences::ReadFlag(DesktopPreferences::PauseIdle, false);

            POINT savedPosition{};
            const bool restorePosition = DesktopPreferences::ReadPosition(savedPosition);
            auto monitorPoint = restorePosition ? savedPosition : POINT{};
            if (restorePosition && monitorPoint.y > std::numeric_limits<LONG>::min()) --monitorPoint.y;
            const auto monitor = MonitorFromPoint(monitorPoint, MONITOR_DEFAULTTONEAREST);
            RECT workArea{};
            if (!MonitorWorkArea(monitor, workArea) || IsRectEmpty(&workArea)) return false;

            const auto initial = PetSize::ClampOrigin(restorePosition ? savedPosition : POINT{workArea.right, workArea.bottom},
                {1, 1}, workArea);
            const DWORD extendedStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | (keepOnTop_ ? WS_EX_TOPMOST : 0);
            if (!CreateWindowExW(extendedStyle, WindowClass, WindowTitle, WS_POPUP, initial.x, initial.y, 1, 1,
                    nullptr, nullptr, instance_, this)) return false;

            dpi_ = GetDpiForWindow(window_);
            if (!renderer_.Initialize(PetSize::Fit(dpi_, PetScale::Default, workArea))) {
                DestroyWindow(window_);
                return false;
            }

            const auto presentInitial = [&](PetScale::Value scale) {
                const auto size = PetSize::Fit(dpi_, scale, workArea);
                auto origin = DefaultOrigin(size, workArea, dpi_);
                if (restorePosition) {
                    const auto x = std::clamp(savedPosition.x, workArea.left, workArea.right - 1);
                    const auto y = std::clamp(savedPosition.y, workArea.top, workArea.bottom);
                    const RECT anchor{x, y, x, y};
                    origin = PetSize::BottomCentered(anchor, size, workArea);
                } else {
                    const RECT suggested{origin.x, origin.y, origin.x + size.cx, origin.y + size.cy};
                    RECT oldBounds{}, overlap{};
                    if (const auto oldPet = FindWindowW(nullptr, L"Little Hippo");
                        oldPet && IsWindowVisible(oldPet) && GetWindowRect(oldPet, &oldBounds) &&
                        IntersectRect(&overlap, &suggested, &oldBounds)) {
                        const auto margin = MulDiv(24, dpi_, 96);
                        origin.x = std::max(workArea.left + margin, oldBounds.left - size.cx - margin);
                        origin = PetSize::ClampOrigin(origin, size, workArea);
                    }
                }
                return renderer_.ResizeAndPresent(window_, Moves::idle[0].resource, size, origin);
            };
            if (!presentInitial(sizeScale_)) {
                if (sizeScale_ == PetScale::Default || !presentInitial(PetScale::Default)) {
                    DestroyWindow(window_);
                    return false;
                }
                sizeScale_ = PetScale::Default;
                restoredDefaultSize_ = true;
            }
            ShowWindow(window_, SW_SHOWNOACTIVATE);
            Idle();
            AddTrayIcon();
            return true;
        }

        bool ProcessDialogMessage(MSG& message) const {
            return settingsDialog_ && IsDialogMessageW(settingsDialog_, &message);
        }

    private:
        static LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
            auto* self = reinterpret_cast<PetWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
            if (message == WM_NCCREATE) {
                self = static_cast<PetWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
                self->window_ = window;
                SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            }
            if (!self) return DefWindowProcW(window, message, wParam, lParam);
            return self->Handle(message, wParam, lParam);
        }

        LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam) {
            if (taskbarCreated_ && message == taskbarCreated_) {
                AddTrayIcon();
                return 0;
            }
            switch (message) {
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                StartPress(Position(lParam), wParam, message == WM_LBUTTONDBLCLK);
                return 0;
            case WM_LBUTTONUP:
                EndPress(Position(lParam));
                return 0;
            case WM_RBUTTONUP:
                CancelClick();
                if (!held_) {
                    if (wParam & MK_SHIFT) ShowMenu(Position(lParam));
                    else ToggleSleep();
                }
                return 0;
            case WM_CONTEXTMENU: {
                POINT anchor{renderer_.Size().cx / 2, renderer_.Size().cy / 2};
                if (lParam != -1) {
                    anchor = Position(lParam);
                    ScreenToClient(window_, &anchor);
                }
                ShowMenu(anchor);
                return 0;
            }
            case WM_MOUSEMOVE:
                MovePointer(Position(lParam));
                return 0;
            case WM_MOUSELEAVE:
                trackingLeave_ = false;
                strokes_.Reset();
                return 0;
            case WM_CAPTURECHANGED:
                CaptureLost();
                return 0;
            case WM_CANCELMODE:
                if (GetCapture() == window_) ReleaseCapture();
                CancelClick();
                return 0;
            case WM_TIMER:
                OnTimer(wParam);
                return 0;
            case TrayMessage:
                OnTrayEvent(lParam);
                return 0;
            case ActivateMessage:
                SetPetVisible(true);
                SetForegroundWindow(window_);
                return 0;
            case WM_KEYDOWN:
                if ((lParam & (1u << 30)) == 0 && OnKey(wParam)) return 0;
                break;
            case WM_DPICHANGED:
                ChangeDpi(HIWORD(wParam), *reinterpret_cast<RECT*>(lParam));
                return 0;
            case WM_DISPLAYCHANGE:
                ConstrainPosition();
                ConstrainSettings();
                break;
            case WM_SETTINGCHANGE:
                if (wParam == SPI_SETWORKAREA) {
                    ConstrainPosition();
                    ConstrainSettings();
                }
                break;
            case WM_DESTROY:
                if (settingsDialog_) DestroyWindow(settingsDialog_);
                RemoveTrayIcon();
                KillTimer(window_, AnimationTimer);
                KillTimer(window_, ClickTimer);
                KillTimer(window_, DragPauseTimer);
                PostQuitMessage(0);
                return 0;
            }
            return DefWindowProcW(window_, message, wParam, lParam);
        }

        bool IsAsleep() const {
            return motion_ == Motion::LyingDown || motion_ == Motion::Sleeping;
        }

        void Play(Playlist playlist, Motion motion = Motion::Action, size_t startFrame = 0) {
            playlist_ = playlist;
            motion_ = motion;
            clip_ = 0;
            frame_ = startFrame;
            strokes_.Reset();
            DrawPose();
        }

        void Idle() {
            Play(Moves::Idle, Motion::Idle);
            if (pauseIdleMotion_) renderer_.TrimCache();
        }

        void ResumeAmbientMotion() {
            if (workMode_) Play(Moves::Typing, Motion::Working);
            else Idle();
        }

        void ToggleWorkMode() {
            workMode_ = !workMode_;
            if (workMode_) {
                SetPetVisible(true);
                if (IsAsleep()) Wake();
                else if (motion_ == Motion::Idle) ResumeAmbientMotion();
            } else if (motion_ == Motion::Working) {
                Idle();
            }
        }

        bool ShouldAnimate() const {
            return petVisible_ && (motion_ != Motion::Idle || !pauseIdleMotion_) &&
                (motion_ != Motion::Drag || playlist_.data() != Moves::Idle.data());
        }

        void DrawPose() {
            if (!petVisible_) return;
            const auto frame = playlist_[clip_][frame_];
            renderer_.Present(window_, frame.resource);
            if (ShouldAnimate()) SetTimer(window_, AnimationTimer, frame.milliseconds, nullptr);
            else KillTimer(window_, AnimationTimer);
        }

        void Advance() {
            if (frame_ + 1 < playlist_[clip_].size()) {
                ++frame_;
            } else if (clip_ + 1 < playlist_.size()) {
                ++clip_;
                frame_ = 0;
            } else if (motion_ == Motion::LyingDown) {
                Play(Moves::Sleep, Motion::Sleeping);
                return;
            } else if (motion_ == Motion::Idle || motion_ == Motion::Working || motion_ == Motion::Sleeping ||
                motion_ == Motion::Drag) {
                clip_ = frame_ = 0;
            } else {
                ResumeAmbientMotion();
                return;
            }
            DrawPose();
        }

        void Wake() {
            const auto reverseFrom = motion_ == Motion::LyingDown ? Moves::wakeUp.size() - 1 - frame_ : 0;
            Play(Moves::WakeUp, Motion::Waking, reverseFrom);
        }

        void ToggleSleep() {
            if (IsAsleep()) Wake();
            else Play(Moves::LieDown, Motion::LyingDown);
        }

        void CancelClick() {
            pendingClick_ = false;
            KillTimer(window_, ClickTimer);
        }

        void CommitClick() {
            if (!pendingClick_) return;
            CancelClick();
            if (IsAsleep()) Wake();
            else Play(Moves::Greet);
        }

        void StartPress(POINT local, WPARAM keys, bool doubleClick) {
            if (!petVisible_ || held_) return;
            if (keys & MK_CONTROL) click_ = Click::Showcase;
            else if (keys & MK_SHIFT) click_ = Click::Wave;
            else if (IsAsleep()) click_ = Click::Wake;
            else if (doubleClick && pendingClick_) click_ = Click::Double;
            else click_ = Click::Single;

            if (click_ == Click::Single) CommitClick();
            else CancelClick();

            strokes_.Reset();
            ClientToScreen(window_, &local);
            press_ = lastDrag_ = local;
            pressTime_ = GetTickCount64();
            SetCapture(window_);
            held_ = GetCapture() == window_;
        }

        void EndPress(POINT local) {
            if (!held_) return;
            MoveDraggedWindow(local);
            const bool wasDrag = dragging_;
            const auto click = click_;
            held_ = dragging_ = false;
            ReleaseCapture();
            KillTimer(window_, DragPauseTimer);

            if (wasDrag) {
                FinishDrag();
                return;
            }
            if (click == Click::Double) {
                Play(Moves::Jump);
            } else if (click == Click::Showcase) {
                Play(Moves::Showcase);
            } else if (click == Click::Wave) {
                Play(Moves::Wave);
            } else if (click == Click::Wake) {
                if (IsAsleep()) Wake();
            } else if (motion_ != Motion::Waking) {
                pendingClick_ = true;
                clickDue_ = pressTime_ + GetDoubleClickTime();
                ScheduleClick();
            }
        }

        void ScheduleClick() {
            const auto now = GetTickCount64();
            if (now >= clickDue_) CommitClick();
            else SetTimer(window_, ClickTimer, static_cast<UINT>(clickDue_ - now), nullptr);
        }

        void MovePointer(POINT local) {
            if (held_) {
                MoveDraggedWindow(local);
                return;
            }
            if (!mouseGestures_ || !petVisible_) return;
            if (!trackingLeave_) {
                TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window_, 0};
                trackingLeave_ = TrackMouseEvent(&tracking);
            }
            if ((motion_ != Motion::Idle && motion_ != Motion::Working) || pendingClick_) return;

            const auto size = renderer_.Size();
            const auto x = static_cast<double>(local.x) * PetSize::Cell.cx / size.cx;
            const auto y = static_cast<double>(local.y) * PetSize::Cell.cy / size.cy;
            switch (strokes_.Move(x, y, GetTickCount64())) {
            case Stroke::Rub: Play(Moves::Rub); break;
            case Stroke::Up: Play(Moves::Stretch); break;
            case Stroke::None: break;
            }
        }

        void MoveDraggedWindow(POINT cursor) {
            ClientToScreen(window_, &cursor);
            if (cursor.x == lastDrag_.x && cursor.y == lastDrag_.y) return;

            const auto deltaX = cursor.x - lastDrag_.x;
            const auto deltaY = cursor.y - lastDrag_.y;
            if (!dragging_) {
                const auto thresholdX = std::max(1, GetSystemMetricsForDpi(SM_CXDRAG, dpi_) / 2);
                const auto thresholdY = std::max(1, GetSystemMetricsForDpi(SM_CYDRAG, dpi_) / 2);
                if (std::abs(cursor.x - press_.x) < thresholdX && std::abs(cursor.y - press_.y) < thresholdY) return;
                dragging_ = true;
                CancelClick();
                Play(Moves::Idle, Motion::Drag);
            }

            if (deltaX != 0) {
                const Playlist gait = deltaX < 0 ? Playlist{Moves::Left} : Playlist{Moves::Right};
                if (playlist_.data() != gait.data()) {
                    Play(gait, Motion::Drag, frame_ % gait[0].size());
                }
                SetTimer(window_, DragPauseTimer, DragPause, nullptr);
            }

            RECT bounds{};
            GetWindowRect(window_, &bounds);
            lastDrag_ = cursor;
            SetWindowPos(window_, nullptr, bounds.left + deltaX, bounds.top + deltaY, 0, 0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        void CaptureLost() {
            if (!held_) return;
            const bool wasDrag = dragging_;
            held_ = dragging_ = false;
            KillTimer(window_, DragPauseTimer);
            if (wasDrag) FinishDrag();
        }

        void OnTimer(WPARAM timer) {
            if (!petVisible_) return;
            if (timer == AnimationTimer && ShouldAnimate()) Advance();
            else if (timer == ClickTimer && pendingClick_) ScheduleClick();
            else if (timer == DragPauseTimer) {
                KillTimer(window_, DragPauseTimer);
                if (dragging_) Play(Moves::Idle, Motion::Drag);
            }
        }

        bool Refit(UINT dpi, PetScale::Value scale, const RECT& anchor, const RECT& workArea) {
            const auto size = PetSize::Fit(dpi, scale, workArea);
            if (size.cx <= 0 || size.cy <= 0) return false;
            const auto origin = PetSize::BottomCentered(anchor, size, workArea);
            if (!renderer_.ResizeAndPresent(window_, playlist_[clip_][frame_].resource, size, origin)) return false;
            strokes_.Reset();
            return true;
        }

        void ChangeDpi(UINT dpi, const RECT& suggested) {
            if (!renderer_.Size().cx) return;
            RECT workArea{};
            if (MonitorWorkArea(MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST), workArea) &&
                Refit(dpi, sizeScale_, suggested, workArea)) {
                dpi_ = dpi;
                RefreshScaleEditor();
            }
        }

        bool ConstrainPosition() {
            RECT bounds{}, workArea{};
            const auto dpi = GetDpiForWindow(window_);
            if (!renderer_.Size().cx || !GetWindowRect(window_, &bounds) ||
                !MonitorWorkArea(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), workArea) ||
                !Refit(dpi, sizeScale_, bounds, workArea)) return false;
            dpi_ = dpi;
            RefreshScaleEditor();
            return true;
        }

        bool SavePosition() const {
            RECT bounds{};
            if (!GetWindowRect(window_, &bounds)) return false;
            return DesktopPreferences::SavePosition({bounds.left + (bounds.right - bounds.left) / 2, bounds.bottom});
        }

        void FinishDrag() {
            if (ConstrainPosition()) SavePosition();
            ResumeAmbientMotion();
        }

        void ResetPosition() {
            RECT workArea{};
            if (!MonitorWorkArea(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), workArea) || IsRectEmpty(&workArea)) {
                Notice(L"Little Hippo could not reset its position.");
                return;
            }
            const auto dpi = GetDpiForWindow(window_);
            const auto size = PetSize::Fit(dpi, sizeScale_, workArea);
            if (size.cx <= 0 || size.cy <= 0 || !renderer_.ResizeAndPresent(window_, playlist_[clip_][frame_].resource,
                    size, DefaultOrigin(size, workArea, dpi))) {
                Notice(L"Little Hippo could not reset its position.");
                return;
            }
            dpi_ = dpi;
            strokes_.Reset();
            RefreshScaleEditor();
            if (!SavePosition()) Notice(L"Windows could not save the new position.");
            SetPetVisible(true);
        }

        void SetPetVisible(bool visible) {
            if (petVisible_ == visible) return;
            petVisible_ = visible;
            if (visible) {
                ConstrainPosition();
                ShowWindow(window_, SW_SHOWNOACTIVATE);
                DrawPose();
                if (!ShouldAnimate()) renderer_.TrimCache();
            } else {
                ShowWindow(window_, SW_HIDE);
                CancelClick();
                KillTimer(window_, AnimationTimer);
                KillTimer(window_, DragPauseTimer);
                strokes_.Reset();
                const bool wasDrag = dragging_;
                held_ = dragging_ = false;
                if (GetCapture() == window_) ReleaseCapture();
                if (wasDrag) FinishDrag();
                renderer_.TrimCache();
            }
            RefreshSettings();
        }

        void Notice(PCWSTR text) const {
            MessageBoxW(settingsDialog_ ? settingsDialog_ : window_, text, WindowTitle, MB_OK | MB_ICONWARNING);
        }

        void SetKeepOnTop(bool enabled) {
            if (!SetWindowPos(window_, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) {
                Notice(L"Little Hippo could not change the window stacking setting.");
                return;
            }
            keepOnTop_ = enabled;
            if (!DesktopPreferences::SaveFlag(DesktopPreferences::KeepOnTop, enabled)) SaveSettingsNotice();
        }

        void SetMouseGestures(bool enabled) {
            mouseGestures_ = enabled;
            strokes_.Reset();
            if (!DesktopPreferences::SaveFlag(DesktopPreferences::MouseGestures, enabled)) SaveSettingsNotice();
        }

        void SetPauseIdleMotion(bool enabled) {
            pauseIdleMotion_ = enabled;
            if (motion_ == Motion::Idle) Idle();
            if (!DesktopPreferences::SaveFlag(DesktopPreferences::PauseIdle, enabled)) SaveSettingsNotice();
        }

        void ToggleStartup() {
            bool enabled = false;
            if (startup_.Toggle(enabled) != ERROR_SUCCESS) Notice(L"Windows could not change the startup setting.");
            RefreshSettings();
        }

        void SaveSettingsNotice() const {
            Notice(L"The setting changed for this session. Windows could not save the preference.");
        }

        void SetPetSize(PetScale::Value scale) {
            if (scale != sizeScale_) {
                RECT bounds{}, workArea{};
                if (!GetWindowRect(window_, &bounds) ||
                    !MonitorWorkArea(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), workArea) ||
                    !Refit(dpi_, scale, bounds, workArea)) {
                    SetScaleFeedback(L"Could not resize. The previous size is still active.");
                    return;
                }
                sizeScale_ = scale;
            }
            restoredDefaultSize_ = false;
            SyncScaleEditor();
            if (PetSize::SavePreference(scale) != ERROR_SUCCESS) {
                SetScaleFeedback(L"Windows could not save this size.");
            }
        }

        static INT_PTR CALLBACK SettingsDialogProcedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
            if (message == WM_INITDIALOG) {
                const auto self = reinterpret_cast<PetWindow*>(lParam);
                SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(self));
                self->settingsDialog_ = dialog;
                self->DecorateSettings();
                SendDlgItemMessageW(dialog, IDC_SIZE_PERCENT, EM_SETLIMITTEXT, SizeInputLimit, 0);
                self->SyncScaleEditor();
                self->RefreshSettings();
                return TRUE;
            }

            const auto self = reinterpret_cast<PetWindow*>(GetWindowLongPtrW(dialog, DWLP_USER));
            if (!self) return FALSE;
            switch (message) {
            case WM_COMMAND:
                if (LOWORD(wParam) == IDCANCEL) {
                    DestroyWindow(dialog);
                    return TRUE;
                }
                if (LOWORD(wParam) == IDC_SIZE_PERCENT && HIWORD(wParam) == EN_CHANGE) {
                    self->RefreshScaleEditor();
                    return TRUE;
                }
                return HIWORD(wParam) == BN_CLICKED && self->OnSettingsCommand(LOWORD(wParam));
            case WM_DPICHANGED:
                PostMessageW(dialog, SettingsDpiMessage, 0, 0);
                break;
            case SettingsDpiMessage:
                self->DecorateSettings();
                self->ConstrainSettings();
                return TRUE;
            case WM_CLOSE:
                DestroyWindow(dialog);
                return TRUE;
            case WM_NCDESTROY:
                if (self->settingsHeading_) DeleteObject(self->settingsHeading_);
                self->settingsHeading_ = nullptr;
                self->settingsDialog_ = nullptr;
                break;
            }
            return FALSE;
        }

        bool OnSettingsCommand(WORD command) {
            switch (command) {
            case IDC_SIZE_DECREASE: StepSize(-1); break;
            case IDC_SIZE_INCREASE: StepSize(1); break;
            case IDC_SIZE_APPLY: ApplySizeInput(); break;
            case IDC_SIZE_RESET: SetPetSize(PetScale::Default); break;
            case IDC_KEEP_ON_TOP: SetKeepOnTop(!keepOnTop_); break;
            case IDC_MOUSE_GESTURES: SetMouseGestures(!mouseGestures_); break;
            case IDC_PAUSE_IDLE: SetPauseIdleMotion(!pauseIdleMotion_); break;
            case IDC_START_AT_LOGIN: ToggleStartup(); return true;
            case IDC_RESET_POSITION: ResetPosition(); break;
            case IDC_VISIBILITY: SetPetVisible(!petVisible_); return true;
            default: return false;
            }
            RefreshSettings();
            return true;
        }

        std::optional<PetScale::Value> ReadSizeInput() const {
            const auto field = GetDlgItem(settingsDialog_, IDC_SIZE_PERCENT);
            if (GetWindowTextLengthW(field) > static_cast<int>(SizeInputLimit)) return std::nullopt;
            wchar_t text[SizeInputLimit + 1]{};
            const auto count = GetWindowTextW(field, text, static_cast<int>(SizeInputLimit + 1));
            return PetScale::Parse(std::wstring_view(text, count));
        }

        void ApplySizeInput() {
            if (const auto scale = ReadSizeInput()) {
                SetPetSize(*scale);
            } else {
                SetScaleFeedback(L"Enter a positive percent with up to two decimal places.");
                const auto field = GetDlgItem(settingsDialog_, IDC_SIZE_PERCENT);
                SetFocus(field);
                SendMessageW(field, EM_SETSEL, 0, -1);
            }
        }

        void StepSize(int direction) {
            SetPetSize(PetScale::Step(ReadSizeInput().value_or(sizeScale_), direction));
        }

        void SetScaleFeedback(PCWSTR text) const {
            if (!settingsDialog_) return;
            const auto feedback = GetDlgItem(settingsDialog_, IDC_SIZE_FEEDBACK);
            SetWindowTextW(feedback, text);
            if (*text) NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, feedback, OBJID_CLIENT, CHILDID_SELF);
        }

        void SyncScaleEditor() const {
            if (!settingsDialog_) return;
            const auto formatted = PetScale::Format<wchar_t>(sizeScale_);
            SetDlgItemTextW(settingsDialog_, IDC_SIZE_PERCENT, formatted.c_str());
            RefreshScaleEditor();
        }

        void RefreshScaleEditor() const {
            if (!settingsDialog_) return;
            const auto draft = ReadSizeInput();
            const auto scale = draft.value_or(sizeScale_);
            const auto decrease = GetDlgItem(settingsDialog_, IDC_SIZE_DECREASE);
            const auto increase = GetDlgItem(settingsDialog_, IDC_SIZE_INCREASE);
            const bool canDecrease = scale > PetScale::Minimum;
            const bool canIncrease = scale < PetScale::Maximum;
            const auto focused = GetFocus();
            if (!canDecrease && focused == decrease) {
                SendMessageW(settingsDialog_, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(increase), TRUE);
            } else if (!canIncrease && focused == increase) {
                SendMessageW(settingsDialog_, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(decrease), TRUE);
            }
            EnableWindow(decrease, canDecrease);
            EnableWindow(increase, canIncrease);

            PCWSTR message = L"";
            if (draft && *draft == sizeScale_) {
                const auto factor = (dpi_ / 96.0) * sizeScale_ / PetScale::Default;
                const auto actual = renderer_.Size();
                if (restoredDefaultSize_) message = L"Could not restore the saved size. Using 100%.";
                else if (PetSize::Cell.cx * factor > actual.cx + 0.5 || PetSize::Cell.cy * factor > actual.cy + 0.5) {
                    message = L"Size is fitted to this screen.";
                }
            }
            SetScaleFeedback(message);
        }

        void DecorateSettings() {
            const auto dpi = GetDpiForWindow(settingsDialog_);
            const auto iconSize = MulDiv(44, dpi, 96);
            if (const auto icon = LoadImageW(instance_, MAKEINTRESOURCEW(1), IMAGE_ICON, iconSize, iconSize, LR_SHARED)) {
                SendDlgItemMessageW(settingsDialog_, IDC_SETTINGS_ICON, STM_SETICON, reinterpret_cast<WPARAM>(icon), 0);
            }
            LOGFONTW font{};
            font.lfHeight = -MulDiv(16, dpi, 72);
            font.lfWeight = FW_SEMIBOLD;
            wcscpy_s(font.lfFaceName, L"Segoe UI");
            if (const auto heading = CreateFontIndirectW(&font)) {
                SendDlgItemMessageW(settingsDialog_, IDC_SETTINGS_TITLE, WM_SETFONT, reinterpret_cast<WPARAM>(heading), TRUE);
                if (settingsHeading_) DeleteObject(settingsHeading_);
                settingsHeading_ = heading;
            }
        }

        void RefreshSettings() const {
            if (!settingsDialog_) return;
            SetDlgItemTextW(settingsDialog_, IDC_VISIBILITY, petVisible_ ? L"&Hide Pet" : L"&Show Pet");
            CheckDlgButton(settingsDialog_, IDC_KEEP_ON_TOP, keepOnTop_ ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(settingsDialog_, IDC_MOUSE_GESTURES, mouseGestures_ ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(settingsDialog_, IDC_PAUSE_IDLE, pauseIdleMotion_ ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(settingsDialog_, IDC_START_AT_LOGIN, startup_.Enabled() ? BST_CHECKED : BST_UNCHECKED);
        }

        void PlaceSettings() const {
            RECT pet{}, dialog{}, workArea{};
            if (!GetWindowRect(window_, &pet) || !GetWindowRect(settingsDialog_, &dialog) ||
                !MonitorWorkArea(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), workArea)) return;

            // Leave room to resize the pet without moving the dialog between clicks.
            const auto largest = PetSize::Fit(dpi_, std::max(PetScale::Preview, sizeScale_), workArea);
            if (largest.cx <= 0 || largest.cy <= 0) return;
            const auto preview = PetSize::BottomCentered(pet, largest, workArea);
            const auto width = dialog.right - dialog.left;
            const auto height = dialog.bottom - dialog.top;
            const auto gap = MulDiv(12, dpi_, 96);
            POINT origin{preview.x - width - gap, preview.y + largest.cy - height};
            if (origin.x < workArea.left) origin.x = preview.x + largest.cx + gap;
            if (origin.x + width > workArea.right) {
                origin.x = preview.x;
                origin.y = preview.y - height - gap;
                if (origin.y < workArea.top) origin.y = preview.y + largest.cy + gap;
            }
            MoveSettingsTo(origin, dialog, workArea);
        }

        void ConstrainSettings() const {
            RECT dialog{}, workArea{};
            if (settingsDialog_ && GetWindowRect(settingsDialog_, &dialog) &&
                MonitorWorkArea(MonitorFromWindow(settingsDialog_, MONITOR_DEFAULTTONEAREST), workArea)) {
                MoveSettingsTo({dialog.left, dialog.top}, dialog, workArea);
            }
        }

        void MoveSettingsTo(POINT origin, const RECT& dialog, const RECT& workArea) const {
            const auto width = dialog.right - dialog.left;
            const auto height = dialog.bottom - dialog.top;
            origin.x = std::clamp(origin.x, workArea.left, std::max(workArea.left, workArea.right - width));
            origin.y = std::clamp(origin.y, workArea.top, std::max(workArea.top, workArea.bottom - height));
            if (origin.x != dialog.left || origin.y != dialog.top) {
                SetWindowPos(settingsDialog_, nullptr, origin.x, origin.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }

        void ShowSettings() {
            if (!settingsDialog_) {
                if (!CreateDialogParamW(instance_, MAKEINTRESOURCEW(IDD_SETTINGS), window_, SettingsDialogProcedure,
                    reinterpret_cast<LPARAM>(this))) {
                    Notice(L"Little Hippo could not open the settings window.");
                    return;
                }
                PlaceSettings();
            } else ConstrainSettings();
            ShowWindow(settingsDialog_, SW_SHOW);
            SetForegroundWindow(settingsDialog_);
        }

        bool OnKey(WPARAM key) {
            switch (key) {
            case VK_ESCAPE: DestroyWindow(window_); break;
            case VK_RETURN: Perform(MenuGreeting); break;
            case VK_SPACE: Perform(MenuJump); break;
            case 'S': Perform(MenuSleep); break;
            default: return false;
            }
            return true;
        }

        NOTIFYICONDATAW TrayData() const {
            NOTIFYICONDATAW icon{};
            icon.cbSize = sizeof(icon);
            icon.hWnd = window_;
            icon.uID = TrayId;
            return icon;
        }

        void AddTrayIcon() {
            if (!trayIcon_) return;
            auto icon = TrayData();
            icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
            icon.uCallbackMessage = TrayMessage;
            icon.hIcon = trayIcon_;
            wcscpy_s(icon.szTip, WindowTitle);
            if (Shell_NotifyIconW(NIM_ADD, &icon)) {
                icon.uVersion = NOTIFYICON_VERSION_4;
                trayVersion4_ = Shell_NotifyIconW(NIM_SETVERSION, &icon);
            }
        }

        void RemoveTrayIcon() const {
            auto icon = TrayData();
            Shell_NotifyIconW(NIM_DELETE, &icon);
        }

        void OnTrayEvent(LPARAM info) {
            const auto event = LOWORD(info);
            const bool opensMenu = trayVersion4_
                ? event == WM_CONTEXTMENU || event == NIN_SELECT || event == NIN_KEYSELECT
                : event == WM_RBUTTONUP || event == WM_LBUTTONUP;
            if (!opensMenu) return;

            NOTIFYICONIDENTIFIER identifier{};
            identifier.cbSize = sizeof(identifier);
            identifier.hWnd = window_;
            identifier.uID = TrayId;
            RECT bounds{};
            POINT anchor{};
            if (SUCCEEDED(Shell_NotifyIconGetRect(&identifier, &bounds))) {
                anchor = {bounds.left, bounds.bottom};
            } else if (!GetCursorPos(&anchor)) {
                return;
            }
            ScreenToClient(window_, &anchor);
            ShowMenu(anchor);
            if (IsWindow(window_) && (!settingsDialog_ || GetForegroundWindow() != settingsDialog_)) {
                auto icon = TrayData();
                Shell_NotifyIconW(NIM_SETFOCUS, &icon);
            }
        }

        void ShowMenu(POINT local) {
            if (held_) return;
            CancelClick();
            const auto menu = CreatePopupMenu();
            if (!menu) return;
            AppendMenuW(menu, MF_STRING, MenuSettings, L"Settings\u2026");
            AppendMenuW(menu, MF_STRING, MenuVisibility, petVisible_ ? L"Hide Pet" : L"Show Pet");
            AppendMenuW(menu, MF_STRING, MenuResetPosition, L"Reset Position");
            AppendMenuW(menu, MF_STRING | (workMode_ ? MF_CHECKED : MF_UNCHECKED), MenuWorkMode, L"Work Mode");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            if (const auto moves = CreatePopupMenu()) {
                for (const auto& item : MoveItems) {
                    AppendMenuW(moves, item.text ? MF_STRING : MF_SEPARATOR, item.command, item.text);
                }
                if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(moves), L"Moves")) DestroyMenu(moves);
            }
            AppendMenuW(menu, MF_STRING, MenuShowcase, L"Play All Moves  (Ctrl + click)");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING | (startup_.Enabled() ? MF_CHECKED : MF_UNCHECKED),
                MenuStartup, L"Start with Windows");
            AppendMenuW(menu, MF_STRING, MenuControls, L"Controls");
            AppendMenuW(menu, MF_STRING, MenuExit, L"Exit");

            ClientToScreen(window_, &local);
            const auto owner = settingsDialog_ && IsWindowVisible(settingsDialog_) ? settingsDialog_ : window_;
            SetForegroundWindow(owner);
            const auto command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                local.x, local.y, owner, nullptr);
            DestroyMenu(menu);
            PostMessageW(owner, WM_NULL, 0, 0);
            if (command) Perform(command);
        }

        void Perform(UINT command) {
            CancelClick();
            for (const auto& item : MoveItems) {
                if (item.command != command || !item.text) continue;
                SetPetVisible(true);
                if (item.command == MenuSleep) ToggleSleep();
                else Play(item.playlist);
                return;
            }
            switch (command) {
            case MenuShowcase: SetPetVisible(true); Play(Moves::Showcase); break;
            case MenuWorkMode: ToggleWorkMode(); break;
            case MenuSettings: ShowSettings(); break;
            case MenuVisibility: SetPetVisible(!petVisible_); break;
            case MenuResetPosition: ResetPosition(); break;
            case MenuStartup: ToggleStartup(); break;
            case MenuExit: DestroyWindow(window_); break;
            case MenuControls:
                MessageBoxW(settingsDialog_ ? settingsDialog_ : window_,
                    L"Click  ·  Wave, then roll\n"
                    L"Double-click  ·  Jump\n"
                    L"Move up from the belly  ·  Stretch\n"
                    L"Brush the belly left and right  ·  Rub belly\n"
                    L"Right-click  ·  Sleep or wake\n"
                    L"Shift + click  ·  Wave\n"
                    L"Ctrl + click  ·  Play all moves\n"
                    L"Hold and drag  ·  Move the pet\n"
                    L"Shift + right-click or tray icon  ·  Menu\n"
                    L"Work Mode  ·  Continuous typing\n"
                    L"Settings  ·  Size, movement, display and startup\n"
                    L"Esc  ·  Exit", WindowTitle, MB_OK);
                break;
            default: break;
            }
        }

        HINSTANCE instance_;
        HWND window_ = nullptr;
        HWND settingsDialog_ = nullptr;
        HFONT settingsHeading_ = nullptr;
        SpriteRenderer renderer_;
        StartupPreference startup_;
        PetStrokes strokes_;
        HICON trayIcon_ = nullptr;
        UINT taskbarCreated_ = 0;
        bool trayVersion4_ = false;
        bool keepOnTop_ = true;
        bool mouseGestures_ = true;
        bool pauseIdleMotion_ = false;
        bool petVisible_ = true;
        bool workMode_ = false;
        UINT dpi_ = 96;
        PetScale::Value sizeScale_ = PetScale::Default;
        bool restoredDefaultSize_ = false;
        Playlist playlist_ = Moves::Idle;
        Motion motion_ = Motion::Idle;
        size_t clip_ = 0;
        size_t frame_ = 0;
        POINT press_{};
        POINT lastDrag_{};
        ULONGLONG pressTime_ = 0;
        ULONGLONG clickDue_ = 0;
        Click click_ = Click::Single;
        bool trackingLeave_ = false;
        bool held_ = false;
        bool dragging_ = false;
        bool pendingClick_ = false;
    };
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    const auto singleInstance = CreateMutexW(nullptr, FALSE, L"Local\\LittleHippoNativeV2");
    if (!singleInstance) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (const auto existing = FindWindowW(WindowClass, nullptr)) PostMessageW(existing, ActivateMessage, 0, 0);
        CloseHandle(singleInstance);
        return 0;
    }

    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        CloseHandle(singleInstance);
        return 1;
    }

    int exitCode = 1;
    {
        PetWindow pet(instance);
        if (pet.Open()) {
            StartupPreference{}.AdoptExistingRegistration();
            MSG message{};
            BOOL next = FALSE;
            while ((next = GetMessageW(&message, nullptr, 0, 0)) > 0) {
                if (pet.ProcessDialogMessage(message)) continue;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (next == 0) exitCode = static_cast<int>(message.wParam);
        } else {
            MessageBoxW(nullptr, L"Little Hippo could not open its animation window.",
                WindowTitle, MB_OK | MB_ICONERROR);
        }
    }

    CoUninitialize();
    CloseHandle(singleInstance);
    return exitCode;
}
