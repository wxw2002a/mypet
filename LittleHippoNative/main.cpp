#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdlib>
#include <string>

#include "animations.h"
#include "input.h"
#include "pet_size_dialog.h"
#include "renderer.h"
#include "startup.h"

namespace {
    constexpr wchar_t WindowClass[] = L"LittleHippoNativeV2";
    constexpr wchar_t WindowTitle[] = L"Little Hippo V2";
    constexpr UINT_PTR AnimationTimer = 1;
    constexpr UINT_PTR ClickTimer = 2;
    constexpr UINT_PTR DragPauseTimer = 3;
    constexpr UINT TrayMessage = WM_APP + 1;
    constexpr UINT TrayId = 1;
    constexpr unsigned DragPause = 190;

    enum class Motion { Idle, Action, Drag, LyingDown, Sleeping, Waking };
    enum class Click { Single, Double, Wave, Showcase, Wake };
    enum Command { MenuGreeting = 101, MenuJump, MenuStretch, MenuRub, MenuSleep,
                   MenuShowcase, MenuControls, MenuStartup, MenuExit, MenuSize };

    POINT Position(LPARAM parameter) { return {GET_X_LPARAM(parameter), GET_Y_LPARAM(parameter)}; }

    bool MonitorWorkArea(HMONITOR monitor, RECT& workArea) {
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info)) return false;
        workArea = info.rcWork;
        return true;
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

            RECT workArea{};
            if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0)) return false;
            dpi_ = GetDpiForSystem();
            sizePercent_ = PetSize::ReadPreference();
            const auto size = PetSize::Fit(dpi_, sizePercent_, workArea);
            if (!renderer_.Initialize(size)) return false;

            const auto margin = MulDiv(24, dpi_, 96);
            auto origin = PetSize::ClampOrigin({workArea.right - size.cx - margin, workArea.bottom - size.cy - margin},
                size, workArea);
            const RECT suggested{origin.x, origin.y, origin.x + size.cx, origin.y + size.cy};
            RECT oldBounds{}, overlap{};
            if (const auto oldPet = FindWindowW(nullptr, L"Little Hippo");
                oldPet && IsWindowVisible(oldPet) && GetWindowRect(oldPet, &oldBounds) &&
                IntersectRect(&overlap, &suggested, &oldBounds)) {
                origin = PetSize::ClampOrigin({oldBounds.left - size.cx - margin, origin.y}, size, workArea);
            }

            const auto created = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                WindowClass, WindowTitle, WS_POPUP, origin.x, origin.y, size.cx, size.cy, nullptr, nullptr,
                instance_, this);
            if (!created) return false;
            if (!renderer_.Present(window_, Moves::idle[0].resource)) {
                DestroyWindow(window_);
                return false;
            }
            ShowWindow(window_, SW_SHOWNOACTIVATE);
            Play(Moves::Idle, Motion::Idle);
            AddTrayIcon();
            return true;
        }

        bool ProcessDialogMessage(MSG& message) const {
            return sizeDialog_ && IsDialogMessageW(sizeDialog_, &message);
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
            case WM_KEYDOWN:
                if ((lParam & (1u << 30)) == 0 && OnKey(wParam)) return 0;
                break;
            case WM_DPICHANGED:
                ChangeDpi(HIWORD(wParam), *reinterpret_cast<RECT*>(lParam));
                return 0;
            case WM_DESTROY:
                if (sizeDialog_) DestroyWindow(sizeDialog_);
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

        void Idle() { Play(Moves::Idle, Motion::Idle); }

        void DrawPose() {
            const auto frame = playlist_[clip_][frame_];
            renderer_.Present(window_, frame.resource);
            SetTimer(window_, AnimationTimer, frame.milliseconds, nullptr);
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
            } else if (motion_ == Motion::Idle || motion_ == Motion::Sleeping || motion_ == Motion::Drag) {
                clip_ = frame_ = 0;
            } else {
                Idle();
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
            if (held_) return;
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
                Idle();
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
            if (!trackingLeave_) {
                TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window_, 0};
                trackingLeave_ = TrackMouseEvent(&tracking);
            }
            if (motion_ != Motion::Idle || pendingClick_) return;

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
            if (wasDrag) Idle();
        }

        void OnTimer(WPARAM timer) {
            if (timer == AnimationTimer) Advance();
            else if (timer == ClickTimer && pendingClick_) ScheduleClick();
            else if (timer == DragPauseTimer) {
                KillTimer(window_, DragPauseTimer);
                if (dragging_) Play(Moves::Idle, Motion::Drag);
            }
        }

        bool Refit(UINT dpi, DWORD percent, const RECT& anchor, const RECT& workArea) {
            const auto size = PetSize::Fit(dpi, percent, workArea);
            if (size.cx <= 0 || size.cy <= 0) return false;
            const auto origin = PetSize::BottomCentered(anchor, size, workArea);
            if (!renderer_.ResizeAndPresent(window_, playlist_[clip_][frame_].resource, size, origin)) return false;
            strokes_.Reset();
            return true;
        }

        void ChangeDpi(UINT dpi, const RECT& suggested) {
            RECT workArea{};
            if (MonitorWorkArea(MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST), workArea) &&
                Refit(dpi, sizePercent_, suggested, workArea)) dpi_ = dpi;
        }

        void SetPetSize(DWORD percent) {
            if (percent != sizePercent_) {
                RECT bounds{}, workArea{};
                if (!GetWindowRect(window_, &bounds) ||
                    !MonitorWorkArea(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), workArea) ||
                    !Refit(dpi_, percent, bounds, workArea)) {
                    MessageBoxW(sizeDialog_, L"Little Hippo could not change size.", WindowTitle, MB_OK | MB_ICONWARNING);
                    return;
                }
                sizePercent_ = percent;
            }
            if (PetSize::SavePreference(percent) != ERROR_SUCCESS) {
                MessageBoxW(sizeDialog_, L"The size changed for this session. Windows could not save the preference.",
                    WindowTitle, MB_OK | MB_ICONWARNING);
            }
        }

        static INT_PTR CALLBACK SizeDialogProcedure(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
            if (message == WM_INITDIALOG) {
                const auto self = reinterpret_cast<PetWindow*>(lParam);
                SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(self));
                self->sizeDialog_ = dialog;
                self->RefreshSizeDialog();
                return TRUE;
            }

            const auto self = reinterpret_cast<PetWindow*>(GetWindowLongPtrW(dialog, DWLP_USER));
            if (!self) return FALSE;
            switch (message) {
            case WM_COMMAND:
                switch (LOWORD(wParam)) {
                case IDC_SIZE_DECREASE:
                case IDC_SIZE_INCREASE:
                    if (HIWORD(wParam) == BN_CLICKED) self->StepSize(LOWORD(wParam) == IDC_SIZE_INCREASE);
                    return TRUE;
                case IDCANCEL:
                    DestroyWindow(dialog);
                    return TRUE;
                }
                break;
            case WM_CLOSE:
                DestroyWindow(dialog);
                return TRUE;
            case WM_NCDESTROY:
                self->sizeDialog_ = nullptr;
                break;
            }
            return FALSE;
        }

        void StepSize(bool increase) {
            auto preset = std::find(PetSize::Presets.begin(), PetSize::Presets.end(), sizePercent_);
            if (preset == PetSize::Presets.end()) return;
            if (increase) {
                if (++preset == PetSize::Presets.end()) return;
            } else {
                if (preset == PetSize::Presets.begin()) return;
                --preset;
            }
            SetPetSize(*preset);
            RefreshSizeDialog();
        }

        void RefreshSizeDialog() const {
            const auto label = std::to_wstring(sizePercent_) + L'%';
            SetDlgItemTextW(sizeDialog_, IDC_SIZE_PERCENT, label.c_str());
            const auto decrease = GetDlgItem(sizeDialog_, IDC_SIZE_DECREASE);
            const auto increase = GetDlgItem(sizeDialog_, IDC_SIZE_INCREASE);
            const bool canDecrease = sizePercent_ > PetSize::Presets.front();
            const bool canIncrease = sizePercent_ < PetSize::Presets.back();
            const auto focused = GetFocus();
            if (!canDecrease && focused == decrease) {
                SendMessageW(sizeDialog_, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(increase), TRUE);
            } else if (!canIncrease && focused == increase) {
                SendMessageW(sizeDialog_, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(decrease), TRUE);
            }
            EnableWindow(decrease, canDecrease);
            EnableWindow(increase, canIncrease);
        }

        void PlaceSizeDialog() const {
            RECT pet{}, dialog{}, workArea{};
            if (!GetWindowRect(window_, &pet) || !GetWindowRect(sizeDialog_, &dialog) ||
                !MonitorWorkArea(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), workArea)) return;

            // Keep the controls clear of the pet at every preset without moving them between clicks.
            const auto largest = PetSize::Fit(dpi_, PetSize::Presets.back(), workArea);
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
            origin.x = std::clamp(origin.x, workArea.left, std::max(workArea.left, workArea.right - width));
            origin.y = std::clamp(origin.y, workArea.top, std::max(workArea.top, workArea.bottom - height));
            SetWindowPos(sizeDialog_, nullptr, origin.x, origin.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }

        void ShowSizeDialog() {
            if (!sizeDialog_) {
                if (!CreateDialogParamW(instance_, MAKEINTRESOURCEW(IDD_PET_SIZE), window_, SizeDialogProcedure,
                    reinterpret_cast<LPARAM>(this))) {
                    MessageBoxW(window_, L"Little Hippo could not open the size settings.",
                        WindowTitle, MB_OK | MB_ICONWARNING);
                    return;
                }
                PlaceSizeDialog();
            }
            ShowWindow(sizeDialog_, SW_SHOW);
            SetForegroundWindow(sizeDialog_);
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
            if (IsWindow(window_) && (!sizeDialog_ || GetForegroundWindow() != sizeDialog_)) {
                auto icon = TrayData();
                Shell_NotifyIconW(NIM_SETFOCUS, &icon);
            }
        }

        void ShowMenu(POINT local) {
            if (held_) return;
            CancelClick();
            const auto menu = CreatePopupMenu();
            if (!menu) return;
            AppendMenuW(menu, MF_STRING, MenuGreeting, L"Greet and Roll");
            AppendMenuW(menu, MF_STRING, MenuJump, L"Jump");
            AppendMenuW(menu, MF_STRING, MenuStretch, L"Stretch");
            AppendMenuW(menu, MF_STRING, MenuRub, L"Rub Belly");
            AppendMenuW(menu, MF_STRING, MenuSleep, IsAsleep() ? L"Wake Up" : L"Sleep");
            AppendMenuW(menu, MF_STRING, MenuShowcase, L"Play All Moves");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, MenuSize, L"Pet Size\u2026");
            AppendMenuW(menu, MF_STRING | (startup_.Enabled() ? MF_CHECKED : MF_UNCHECKED),
                MenuStartup, L"Start with Windows");
            AppendMenuW(menu, MF_STRING, MenuControls, L"Controls");
            AppendMenuW(menu, MF_STRING, MenuExit, L"Exit");

            ClientToScreen(window_, &local);
            SetForegroundWindow(window_);
            const auto command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                local.x, local.y, window_, nullptr);
            DestroyMenu(menu);
            PostMessageW(window_, WM_NULL, 0, 0);
            if (command) Perform(command);
        }

        void Perform(UINT command) {
            CancelClick();
            switch (command) {
            case MenuGreeting: Play(Moves::Greet); break;
            case MenuJump: Play(Moves::Jump); break;
            case MenuStretch: Play(Moves::Stretch); break;
            case MenuRub: Play(Moves::Rub); break;
            case MenuSleep: ToggleSleep(); break;
            case MenuShowcase: Play(Moves::Showcase); break;
            case MenuSize: ShowSizeDialog(); break;
            case MenuStartup: {
                bool enabled = false;
                if (startup_.Toggle(enabled) != ERROR_SUCCESS) {
                    MessageBoxW(window_, L"Windows could not change the startup setting.",
                        WindowTitle, MB_OK | MB_ICONWARNING);
                }
                break;
            }
            case MenuExit: DestroyWindow(window_); break;
            case MenuControls:
                MessageBoxW(window_,
                    L"Click  ·  Wave, then roll\n"
                    L"Double-click  ·  Jump\n"
                    L"Move up from the belly  ·  Stretch\n"
                    L"Brush the belly left and right  ·  Rub belly\n"
                    L"Right-click  ·  Sleep or wake\n"
                    L"Shift + click  ·  Wave\n"
                    L"Ctrl + click  ·  Play all moves\n"
                    L"Hold and drag  ·  Move the pet\n"
                    L"Shift + right-click  ·  Menu\n"
                    L"Esc  ·  Exit", WindowTitle, MB_OK);
                break;
            default: break;
            }
        }

        HINSTANCE instance_;
        HWND window_ = nullptr;
        HWND sizeDialog_ = nullptr;
        SpriteRenderer renderer_;
        StartupPreference startup_;
        PetStrokes strokes_;
        HICON trayIcon_ = nullptr;
        UINT taskbarCreated_ = 0;
        bool trayVersion4_ = false;
        UINT dpi_ = 96;
        DWORD sizePercent_ = PetSize::Default;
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
        if (const auto existing = FindWindowW(WindowClass, nullptr)) SetForegroundWindow(existing);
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
