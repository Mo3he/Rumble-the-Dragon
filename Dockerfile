ARG ARCH=aarch64
ARG VERSION=12.10.0
ARG UBUNTU_VERSION=24.04
FROM docker.io/axisecp/acap-native-sdk:${VERSION}-${ARCH}-ubuntu${UBUNTU_VERSION}
WORKDIR /opt/app
COPY ./app .
COPY LICENSE THIRD_PARTY_NOTICES.md ./
RUN . /opt/axis/acapsdk/environment-setup* && acap-build . -a settings -a clips -a THIRD_PARTY_NOTICES.md
