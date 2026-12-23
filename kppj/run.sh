JAVA_HOME=$PREFIX/lib/jvm/java-21-openjdk sh build.sh
.build/kppj main.kpp
java --enable-native-access=ALL-UNNAMED --enable-preview -cp out Main