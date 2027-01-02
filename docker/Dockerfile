# 'deploy' is an unpacked Linux release (the archive's objeck-lang folder, renamed).
FROM debian:bookworm-slim

# GTK and GStreamer are what the OpenCV library needs to load.
RUN apt-get update && apt-get upgrade -y && apt-get -y install \
	vim libssl-dev unixodbc-dev libsdl2-dev \
	libsdl2-image-dev libsdl2-ttf-dev \
	libsdl2-mixer-dev libreadline-dev unzip libeigen3-dev \
	libgtk-3-0 libgstreamer1.0-0 libgstreamer-plugins-base1.0-0
COPY deploy /opt/objeck/
ENV PATH="${PATH}:/opt/objeck/bin"
ENV OBJECK_LIB_PATH="/opt/objeck/lib"
RUN mkdir -p /home/objeck
WORKDIR /home/objeck

# CMD obc -in "\"Hello World\"->PrintLine()" && \
# obr program.obe
# ENTRYPOINT ["/bin/bash"]