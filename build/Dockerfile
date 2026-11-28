# Generator for DICOM images with burned-in text (render_char_to_28x28).
#
# Build from the repository root (builds the local source, for arm64 and amd64):
#   docker buildx build --platform linux/amd64,linux/arm64 -f build/Dockerfile -t render_char_to_28x28 --load .
#
# Debian 13 (trixie): GDCM 3.0.24, Boost 1.83, FreeType 2.13.

ARG DEBIAN_RELEASE=trixie

FROM debian:${DEBIAN_RELEASE}-slim AS build
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update -qq \
 && apt-get install -yq --no-install-recommends \
      build-essential cmake pkg-config \
      libgdcm-dev libboost-dev libboost-system-dev libboost-filesystem-dev libboost-timer-dev \
      libboost-date-time-dev libfreetype-dev libpng-dev libjpeg-dev zlib1g-dev libxml2-dev libxslt1-dev \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt main.cpp png162dcm.cpp pngEnhance.cpp json.hpp optionparser.h markov_chain.h text_scene.h forwardModel.json ./
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j"$(nproc)"

FROM debian:${DEBIAN_RELEASE}-slim
ARG DEBIAN_FRONTEND=noninteractive
# fonts used by the configuration files: mono, sans and serif fonts (also bold/condensed), bitmap fonts like on
# modality consoles (terminus, X11 misc-fixed), and fonts of web pages and reports (Calibri/Arial/Times metric clones)
RUN apt-get update -qq \
 && apt-get install -yq --no-install-recommends \
      libgdcm3.0t64 libboost-filesystem1.83.0 libboost-timer1.83.0 libboost-date-time1.83.0 \
      libfreetype6 libpng16-16t64 \
      fonts-dejavu-core fonts-dejavu-extra fonts-liberation fonts-freefont-ttf fonts-croscore \
      fonts-crosextra-carlito fonts-crosextra-caladea fonts-open-sans fonts-roboto-unhinted fonts-lato \
      fonts-cantarell fonts-urw-base35 fonts-hack fonts-inconsolata fonts-go fonts-courier-prime \
      fonts-noto-mono fonts-terminus-otb xfonts-base \
 && rm -rf /var/lib/apt/lists/*
COPY --from=build /src/build/renderText /src/build/png162dcm /src/build/pngEnhance /usr/local/bin/
COPY forwardModel.json /usr/local/share/render_char_to_28x28/forwardModel.json
RUN useradd --create-home --uid 1000 render
USER render
WORKDIR /home/render
