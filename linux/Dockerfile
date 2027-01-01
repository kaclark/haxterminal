# Pass the GTK browser checkout with --build-context haxbrowser=../haxbrowser
FROM ubuntu:24.04
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential pkg-config libgtk-3-dev libepoxy-dev libpng-dev zlib1g-dev libjson-glib-dev \
    libwebkit2gtk-4.1-dev libsqlite3-dev libsoup-3.0-dev libsecret-1-dev libglib2.0-dev \
    librsvg2-dev libfreetype-dev curl ca-certificates xz-utils patch bubblewrap xdg-dbus-proxy \
    dbus-x11 gnome-keyring weston xvfb xauth xdotool libgl1-mesa-dri fonts-dejavu-core \
    python3 python3-pil chafa mpv ffmpeg && rm -rf /var/lib/apt/lists/*
RUN install -d -o ubuntu -g ubuntu /work/haxbrowser /work/haxterminal
USER ubuntu
WORKDIR /work/haxbrowser
COPY --from=haxbrowser --chown=ubuntu:ubuntu Makefile LICENSE ./
COPY --from=haxbrowser --chown=ubuntu:ubuntu src/ src/
COPY --from=haxbrowser --chown=ubuntu:ubuntu assets/ assets/
COPY --from=haxbrowser --chown=ubuntu:ubuntu tests/passwords.py tests/integration.py tests/
RUN make -j4
WORKDIR /work/haxterminal
COPY --chown=ubuntu:ubuntu Makefile COPYING ./
COPY --chown=ubuntu:ubuntu src/ src/
COPY --chown=ubuntu:ubuntu vendor/ vendor/
COPY --chown=ubuntu:ubuntu assets/ assets/
COPY --chown=ubuntu:ubuntu browser/ browser/
RUN make -j4 && make -j4 WITH_BROWSER=1 && make WITH_BROWSER=1 install PREFIX=/home/ubuntu/.local
COPY --chown=ubuntu:ubuntu tests/ tests/
COPY --chown=ubuntu:ubuntu linux/test.sh linux/wayland.sh linux/
CMD ["sh", "linux/test.sh"]
