#!/bin/bash
# Build script for aligram
set -e
echo "Building aligram server..."
g++ -std=c++17 -O2 -Iinclude src/server.cpp -o aligram_server -lsqlite3 -lpthread
echo "Build complete -> ./aligram_server"
echo "Run it with: ./aligram_server 8080"
