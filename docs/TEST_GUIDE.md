# OX03C10 test guide (ISP photo, video, HDMI)

Board with an image built with `meta-ox03c10` (kernel, dtb and `/root/v4l2-init.sh`).
All pictures go through the Renesas ISP: `/dev/video0fr`, 1920x1080, 30 fps.

## 1. Start the camera and the ISP

Once after every boot, about 15 s:
```sh
cd /root && ./v4l2-init.sh
```
Expected: `preset=0, (1920, 1080) => 1920x1080+0+0` and `v4l2-init.sh: done.`

HDR mode, for scenes with a lamp, a window or the sun in view:
```sh
cd /root && ./v4l2-init.sh hdr
```
Expected: `preset=2, ...`. All commands below stay the same. To go back to the normal
mode run `./v4l2-init.sh`. Stop preview and recording before changing the mode.

## 2. HDMI preview

Connect the HDMI board and the monitor before power-on.
```sh
export WAYLAND_DISPLAY=/run/wayland-0
gst-launch-1.0 v4l2src device=/dev/video0fr io-mode=dmabuf ! \
  video/x-raw,width=1920,height=1080,format=NV12 ! \
  queue max-size-buffers=4 max-size-bytes=0 max-size-time=0 ! \
  waylandsink fullscreen=true sync=false
```
Stop with `Ctrl+C`. Rotated picture: add `rotate-method=90r` or `rotate-method=90l`
after `waylandsink`.

## 3. Take a photo

```sh
v4l2-ctl -d /dev/video0fr --set-fmt-video=width=1920,height=1080,pixelformat=NV12 \
  --stream-mmap --stream-skip=300 --stream-count=1 --stream-to=/tmp/photo.nv12
gst-launch-1.0 -q filesrc location=/tmp/photo.nv12 ! \
  rawvideoparse width=1920 height=1080 format=nv12 ! \
  videoconvert ! jpegenc quality=92 ! filesink location=/root/photo.jpg
```
The first 300 frames (10 s) are skipped: exposure and white balance need 5 to 8 s to
settle.

## 4. Record a video

10 s of H.264 (`num-buffers` = seconds x 30):
```sh
gst-launch-1.0 -e v4l2src device=/dev/video0fr io-mode=dmabuf num-buffers=300 ! \
  video/x-raw,width=1920,height=1080,format=NV12 ! \
  queue max-size-buffers=4 max-size-bytes=0 max-size-time=0 ! \
  omxh264enc control-rate=1 target-bitrate=8000000 use-dmabuf=true ! \
  h264parse ! qtmux ! filesink location=/root/video.mp4
```
H.265: use `omxh265enc` and `h265parse`. Without `num-buffers` it records until
`Ctrl+C`; keep `-e`, otherwise the mp4 file is not closed correctly. The first 5 to 8 s
show the exposure settling.

Use `control-rate=1`. With `control-rate=2` the encoder sometimes ignored the target
bitrate (40 to 110 Mbps instead of 8) and filled the storage.

Copy the files, on the PC:
```sh
scp root@<board-ip>:/root/photo.jpg root@<board-ip>:/root/video.mp4 .
```

## 5. Frame rate

```sh
gst-launch-1.0 -v v4l2src device=/dev/video0fr num-buffers=150 ! \
  video/x-raw,width=1920,height=1080,format=NV12 ! \
  fpsdisplaysink video-sink=fakesink text-overlay=false sync=false 2>&1 | grep average | tail -1
```
Expected: about 30 fps, `dropped: 0`.

## 6. HDR check

Point the camera at a lit lamp and take one photo in each mode (section 3, with a
different file name). In normal mode the lamp is one flat white area; in HDR mode it
still has detail inside and the darker parts have less noise. With a white ceiling
around the lamp the difference is small; it is easier to see with a bright lamp or
window and dark objects in the same picture.

## 7. Problems

| Problem | Check |
|---|---|
| No picture, the command waits | `dmesg \| grep -i -E "ox03c10\|lanes found"`: chip ID `58 03 43` and `2 lanes found` |
| `4 lanes found` | old dtb: copy `Image` and the dtb of this layer |
| `unknown mode - hdr` | old `v4l2-init.sh`: copy the one of this layer to `/root` |
| HDR picture pink or very dark | old kernel with the new script: copy the `Image` built with this layer, reboot |
| `(3864, 2176)` in the init output | old `v4l2-init.sh`: copy the one of this layer to `/root` |
| `Failed to connect to Wayland display` | `systemctl status weston`; connect HDMI, then `systemctl restart weston` |
| White picture after changing the mode, `ac_isp4uf ... already opened` in `dmesg` | an old ISP program is still running: use the `v4l2-init.sh` of this layer, or run `killall mali_iv021_isp-single.elf` first |
| `No space left on the resource` | storage full: `df -h /`, delete old videos |
| `Device or resource busy` | another program uses the camera: `ps -ef \| grep -E "gst-launch\|v4l2-ctl"` |
| Blurred picture | adjust the lens focus |
