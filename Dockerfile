FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

# компилятор, cmake и nlohmann/json для роутера
RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ \
    cmake \
    make \
    nlohmann-json3-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app

COPY CMakeLists.txt ./
COPY src ./src

RUN cmake -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF && cmake --build build -j

EXPOSE 8080

ENTRYPOINT ["./build/server"]
CMD ["--port", "8080", "--threads", "8"]
