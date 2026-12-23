cmake -B .build -S .
cp .build/compile_commands.json .
cmake --build .build