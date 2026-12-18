# OpenKey (bản fork cho Windows)

Bản fork của [OpenKey](https://github.com/tuyenvm/OpenKey), bộ gõ tiếng Việt nguồn mở của Mai Vũ Tuyên. Bản fork này chỉ sửa bản Windows và phần engine dùng chung. Tính năng, cách dùng và các bản macOS, Linux xem ở [README của bản gốc](https://github.com/tuyenvm/OpenKey#readme).

Bản macOS dùng chung engine nhưng chưa được build lại hay kiểm thử với các thay đổi này.

## Tải về

- Bản build sẵn: [Releases](https://github.com/lamdo317/OpenKey/releases). Giải nén rồi chạy `OpenKey64.exe` (Windows 64-bit) hoặc `OpenKey32.exe` (32-bit).
- Hoặc build từ mã nguồn (xem [Build](#build)).

Nếu bạn định dùng **Khởi động lại với quyền quản trị**, hãy giải nén vào thư mục mà chỉ quản trị viên được ghi, ví dụ `C:\Program Files\OpenKey`. Lệnh này chạy với quyền quản trị tệp `.exe` đang nằm trong thư mục, nên ở một thư mục người dùng ghi được (Desktop, Documents, Downloads), chương trình khác có thể thay tệp đó trước.

## Thay đổi so với bản gốc

### Quyền quản trị

- OpenKey chạy với quyền của người dùng hiện tại, không còn tự yêu cầu quyền Admin. Khi cần gõ trong ứng dụng chạy với quyền quản trị, chọn **Hệ thống** → **Khởi động lại với quyền quản trị**. Quyền này chỉ áp dụng cho lần chạy đó.
- Khi chạy với quyền quản trị, OpenKey luôn gửi từng phím, không dùng Clipboard, không nạp và không mở rộng gõ tắt, và từ chối chuyển mã, chuyển mã nhanh, sửa gõ tắt và mở liên kết. Lần chạy bình thường sau đó vẫn giữ nguyên cài đặt của bạn.
- Thư viện DLL chỉ được nạp từ `System32`.
- Bản Release bật Control Flow Guard và tương thích CET.

### Clipboard

- **Dùng Clipboard để gửi phím** chỉ dùng Clipboard khi nó đang trống hoặc vẫn chứa dữ liệu do bộ gõ vừa tạo. Nội dung bạn sao chép không bị ghi đè.
- Văn bản gõ qua Clipboard không vào lịch sử Clipboard và không đồng bộ sang thiết bị khác. Các chương trình khác trên máy vẫn đọc được, chú thích của tùy chọn có nói rõ điều này.
- **Chuyển mã nhanh** giữ các đánh dấu riêng tư của nội dung gốc (không lưu lịch sử, không đồng bộ), và khôi phục nội dung gốc nếu ghi lỗi.

### Gõ phím

- Khi chuyển sang cửa sổ khác, OpenKey quên từ đang gõ và các từ trước đó, nên Backspace không gõ lại chữ của cửa sổ cũ. Trước đây việc này phụ thuộc vào **Chuyển chế độ thông minh**.
- Lịch sử để sửa từ bằng Backspace chỉ giữ khoảng 16 từ gần nhất và được xóa sạch khỏi bộ nhớ khi bỏ đi.
- Trong ô mật khẩu Win32 tiêu chuẩn, OpenKey không giữ lịch sử từ và luôn gửi từng phím. Ô mật khẩu trong trình duyệt và ứng dụng UWP, WPF chưa được nhận ra.
- Bỏ tùy chọn hỗ trợ ứng dụng Metro: tùy chọn này gửi Backspace tới mọi cửa sổ và có thể làm treo bộ gõ.
- Nhả phím Shift đang giữ trong lúc gửi Backspace, để thanh địa chỉ Firefox không hiểu thành Shift+Backspace (xóa gợi ý).
- Một ứng dụng bị treo không còn làm Windows gỡ bộ gõ: OpenKey hỏi IME của cửa sổ với thời hạn 20 ms.

### Gõ tắt

- Từ chối ký tự điều khiển trong gõ tắt, khi sửa, khi nhập tệp và khi nạp cài đặt đã lưu. Nội dung gõ tắt vẫn cho phép tab và xuống dòng (gửi phím Enter). Nhập tệp lỗi không làm mất gõ tắt đang có.
- Xuất tệp bỏ qua các gõ tắt nhiều dòng và báo lại.
- Cảnh báo không lưu mật khẩu trong gõ tắt vì gõ tắt và tệp xuất không được mã hóa.

### Engine

- Sửa lỗi đọc trước đầu bộ đệm khi gõ phím đứng riêng trên từ trống.
- Sửa lỗi gõ tắt phụ âm đầu và cuối báo số ký tự nhiều hơn số đã ghi khi từ gần đầy (32 ký tự).
- Giới hạn tên ứng dụng trong dữ liệu **Chuyển chế độ thông minh** ở 255 byte, để bản ghi sau không bị lệch.

### Khác

- Bỏ kiểm tra bản mới và dự án cập nhật cũ `OpenKeyUpdate`. Bản Windows không còn truy cập mạng.
- Kiểm tra đúng tiến trình OpenKey trước khi coi là đang chạy, và báo lỗi khi tên bị chương trình khác chiếm.
- Tạo lối tắt trên Desktop báo lỗi thay vì lưu sai đường dẫn.
- Liên kết trang chủ dùng HTTPS.

## Build

Cần Visual Studio 2022 (toolset v143) với **Desktop development with C++**. Mở Developer PowerShell tại thư mục gốc của kho mã nguồn:

```powershell
$project = '.\Sources\OpenKey\win32\OpenKey'
msbuild $project -m -p:Configuration=Release -p:Platform=x64
msbuild $project -m -p:Configuration=Release -p:Platform=x86
```

Tệp chạy nằm ở `Sources\OpenKey\win32\OpenKey\Release\x64\OpenKey64.exe` và `Release\x86\OpenKey32.exe`.

## Kiểm thử

Workflow GitHub Actions (`.github/workflows/msbuild.yml`) build cả hai nền tảng và chạy hai bộ kiểm thử. Để chạy trên máy:

```powershell
$project = '.\Sources\OpenKey\win32\OpenKey'
# Clipboard, phím gửi đi và quyền quản trị (mô phỏng)
msbuild "$project\Tests\ClipboardRegression.vcxproj" -m -p:Configuration=Release -p:Platform=x64
& "$project\Local\ClipboardRegression\x64\Release\ClipboardRegression.exe"
# Engine, build với AddressSanitizer
msbuild "$project\Tests\EngineBoundary.vcxproj" -m -p:Configuration=Release -p:Platform=Win32
& "$project\Local\EngineBoundary\Win32\Release\EngineBoundary.exe"
```

## Giấy phép

GPL, như bản gốc. Tác giả OpenKey: Mai Vũ Tuyên ([tuyenvm/OpenKey](https://github.com/tuyenvm/OpenKey)).
