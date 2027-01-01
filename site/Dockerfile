FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates curl gcc libc6-dev clang lld && rm -rf /var/lib/apt/lists/*
WORKDIR /src
RUN curl -fsSL --retry 3 https://codeload.github.com/boazsegev/facil.io/tar.gz/251fde954fa8e15178b31c269fbfc3d7cd44f8c6 -o fio.tar.gz && \
    echo "b246f58cc4f96bad3e21aa0a76c0699fdb009d7154301b502fe2d26090f4adef  fio.tar.gz" | sha256sum -c - && \
    tar -xzf fio.tar.gz --strip-components=1
WORKDIR /src/lib/facil
RUN gcc -O2 -pthread -I. -Ihttp -Ihttp/parsers -Ifiobj -Itls -c fio.c http/*.c fiobj/*.c tls/fio_tls_missing.c
COPY server.c client.c ./
RUN gcc -O2 -Wall -Wextra -pthread -I. -Ihttp -Ihttp/parsers -Ifiobj -Itls server.c *.o -lm -o /server && \
    clang --target=wasm32 -Oz -nostdlib -Wl,--no-entry -Wl,--strip-all -Wl,--export-dynamic client.c -o /client.wasm

FROM debian:bookworm-slim
WORKDIR /app
COPY --from=build /src/LICENSE /app/facil.io-LICENSE
COPY --from=build /server ./
COPY --from=build /client.wasm public/
COPY public/ public/
USER 65534:65534
EXPOSE 8080
CMD ["./server"]
