# Hướng dẫn test OX03C10 (chụp ảnh, quay video, HDMI qua ISP)

Board chạy image build với `meta-ox03c10` (kernel, dtb và `/root/v4l2-init.sh`).
Mọi hình đều qua ISP Renesas: `/dev/video0fr`, 1920x1080, 30 fps.

## 1. Khởi động camera và ISP

Chạy một lần sau mỗi lần boot, khoảng 15 giây:
```sh
cd /root && ./v4l2-init.sh
```
Kết quả đúng: `preset=0, (1920, 1080) => 1920x1080+0+0` và `v4l2-init.sh: done.`

Mode HDR, dùng khi trong hình có đèn, cửa sổ hoặc mặt trời:
```sh
cd /root && ./v4l2-init.sh hdr
```
Kết quả đúng: `preset=2, ...`. Các lệnh bên dưới giữ nguyên. Về lại mode thường: chạy
`./v4l2-init.sh`. Dừng xem hình và quay video trước khi đổi mode.

## 2. Xem hình trên HDMI

Cắm board HDMI và màn hình trước khi bật nguồn.
```sh
export WAYLAND_DISPLAY=/run/wayland-0
gst-launch-1.0 v4l2src device=/dev/video0fr io-mode=dmabuf ! \
  video/x-raw,width=1920,height=1080,format=NV12 ! \
  queue max-size-buffers=4 max-size-bytes=0 max-size-time=0 ! \
  waylandsink fullscreen=true sync=false
```
Dừng bằng `Ctrl+C`. Hình bị xoay: thêm `rotate-method=90r` hoặc `rotate-method=90l`
vào sau `waylandsink`.

## 3. Chụp ảnh

```sh
v4l2-ctl -d /dev/video0fr --set-fmt-video=width=1920,height=1080,pixelformat=NV12 \
  --stream-mmap --stream-skip=300 --stream-count=1 --stream-to=/tmp/photo.nv12
gst-launch-1.0 -q filesrc location=/tmp/photo.nv12 ! \
  rawvideoparse width=1920 height=1080 format=nv12 ! \
  videoconvert ! jpegenc quality=92 ! filesink location=/root/photo.jpg
```
Lệnh bỏ 300 khung đầu (10 giây) vì ISP cần 5 đến 8 giây để chỉnh sáng và cân bằng
trắng.

## 4. Quay video

H.264, 10 giây (`num-buffers` = số giây x 30):
```sh
gst-launch-1.0 -e v4l2src device=/dev/video0fr io-mode=dmabuf num-buffers=300 ! \
  video/x-raw,width=1920,height=1080,format=NV12 ! \
  queue max-size-buffers=4 max-size-bytes=0 max-size-time=0 ! \
  omxh264enc control-rate=1 target-bitrate=8000000 use-dmabuf=true ! \
  h264parse ! qtmux ! filesink location=/root/video.mp4
```
H.265: dùng `omxh265enc` và `h265parse`. Bỏ `num-buffers` để quay tới khi bấm
`Ctrl+C`; giữ `-e`, nếu không file mp4 sẽ hỏng. Trong 5 đến 8 giây đầu độ sáng còn thay
đổi.

Dùng `control-rate=1`. Với `control-rate=2`, bộ nén đôi khi bỏ qua mức đã đặt (40 đến
110 Mbps thay vì 8) và làm đầy bộ nhớ.

Chép file về, chạy trên máy tính:
```sh
scp root@<board-ip>:/root/photo.jpg root@<board-ip>:/root/video.mp4 .
```

## 5. Đo fps

```sh
gst-launch-1.0 -v v4l2src device=/dev/video0fr num-buffers=150 ! \
  video/x-raw,width=1920,height=1080,format=NV12 ! \
  fpsdisplaysink video-sink=fakesink text-overlay=false sync=false 2>&1 | grep average | tail -1
```
Kết quả đúng: khoảng 30 fps, `dropped: 0`.

## 6. Kiểm tra HDR

Chĩa camera vào một bóng đèn đang sáng, chụp mỗi mode một tấm (mục 3, đổi tên file).
Mode thường: bóng đèn là một mảng trắng phẳng. Mode HDR: bên trong bóng đèn còn chi
tiết, vùng tối ít nhiễu hơn. Nếu quanh đèn là trần trắng thì khác biệt nhỏ; dễ thấy
nhất khi trong hình có đèn hoặc cửa sổ rất sáng cùng với đồ vật tối.

## 7. Khi bị lỗi

| Hiện tượng | Kiểm tra |
|---|---|
| Không có hình, lệnh đứng yên | `dmesg \| grep -i -E "ox03c10\|lanes found"`: phải có chip ID `58 03 43` và `2 lanes found` |
| `4 lanes found` | dtb cũ: chép lại `Image` và dtb build từ layer này |
| `unknown mode - hdr` | script cũ: chép `v4l2-init.sh` của layer này vào `/root` |
| Hình HDR bị hồng hoặc rất tối | kernel cũ chạy với script mới: chép `Image` build với layer này rồi reboot |
| `v4l2-init.sh` in ra `(3864, 2176)` | script cũ: chép `v4l2-init.sh` của layer này vào `/root` |
| `Failed to connect to Wayland display` | `systemctl status weston`; cắm HDMI rồi chạy `systemctl restart weston` |
| Hình trắng xóa sau khi đổi mode, `dmesg` có `ac_isp4uf ... already opened` | chương trình ISP cũ còn chạy: dùng `v4l2-init.sh` của layer này, hoặc chạy `killall mali_iv021_isp-single.elf` trước |
| `No space left on the resource` | hết bộ nhớ: xem `df -h /`, xóa video cũ |
| `Device or resource busy` | chương trình khác đang dùng camera: `ps -ef \| grep -E "gst-launch\|v4l2-ctl"` |
| Hình mờ | chỉnh nét ống kính |
