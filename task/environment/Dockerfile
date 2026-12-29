FROM python:3.13-slim-bookworm
RUN apt-get update \
 && apt-get install -y --no-install-recommends g++ make git \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY reference/ /app/reference/
COPY examples.jsonl /app/examples.jsonl
COPY starter/ /app/
