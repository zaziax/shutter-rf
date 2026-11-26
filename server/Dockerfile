FROM node:22-bookworm-slim

WORKDIR /app

# better-sqlite3 在没有预编译包的平台上需要现场编译
RUN apt-get update \
    && apt-get install -y --no-install-recommends python3 make g++ ca-certificates \
    && rm -rf /var/lib/apt/lists/*

COPY package.json package-lock.json ./
RUN npm ci --omit=dev && npm cache clean --force

COPY src ./src
COPY web ./web

ENV NODE_ENV=production
EXPOSE 8080

CMD ["node", "src/index.js"]
