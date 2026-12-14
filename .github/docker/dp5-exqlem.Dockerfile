# syntax=docker/dockerfile:1
# The action passes the exact registry digest pulled for this run.
ARG EXQLEM_BASE=ghcr.io/therainbowphoenix/exqlem:latest
FROM ${EXQLEM_BASE}

# DP5 runtime tools. The Linux vhci/cdc_ether drivers and namespace
# management still belong to the runner, never a privileged container.
RUN apt-get update && apt-get install -y --no-install-recommends \
      python3-pil iproute2 iputils-ping usbutils \
    && rm -rf /var/lib/apt/lists/*

# ExQlem ships these runtime helpers from the same revision as QEMU.
# Provide a stable DP5-specific export location for the host harness.
RUN for helper in usbhost.py usbip_bridge.py; do \
      test -s "/usr/share/exqlem/usb-tools/$helper" || { \
        echo "Incompatible ExQlem base: missing USB/IP runtime helper $helper" >&2; exit 1; }; \
    done && \
    install -d /opt/dp5/usb-tools && \
    install -m 0644 /usr/share/exqlem/usb-tools/usbhost.py \
      /usr/share/exqlem/usb-tools/usbip_bridge.py /opt/dp5/usb-tools/ && \
    PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=/opt/dp5/usb-tools python3 -c \
      'from PIL import Image; from usbhost import UsbHost, read_guest_descriptors; import usbip_bridge'

LABEL org.opencontainers.image.title="DP5 ExQlem integration runtime"
