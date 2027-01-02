# PocketShell (ARM64)
Build: đặt llvm-mingw vào PATH, chạy `make`.

## Cài đặt an toàn (trong thư mục chứa explorer.exe của PocketNT)
1. Sao lưu cả container. Mở `cmd` (giữ cửa sổ này).
2. `copy explorer.exe explorer_orig.exe`
3. Chạy thử trước: `taskkill /f /im explorer.exe` rồi `explorer_win10.exe`
4. Ổn thì: `ren explorer.exe explorer.old` và `copy explorer_win10.exe explorer.exe`
5. Đổi bản: `taskkill /f /im explorer.exe` rồi `copy /y explorer_win11.exe explorer.exe`
6. Khôi phục: `copy /y explorer_orig.exe explorer.exe`

## Phím/thao tác
Ctrl+Esc: Start. Chuột phải nút Start: Task Manager, cmd, thoát về bản gốc.
App ghim: đặt .lnk vào `%APPDATA%\PocketShell\Pinned`.

## Chưa có
Icon desktop, trình quản lý file (lời gọi có đường dẫn chuyển cho explorer_orig.exe), autostart, balloon thông báo.
