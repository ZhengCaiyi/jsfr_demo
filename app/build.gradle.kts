plugins { id("com.android.application") }
val prepareRuntime=tasks.register<Exec>("prepareSrRuntime") {
 inputs.file(rootProject.file("tools/jsfr/prepare_android_runtime.py"))
 outputs.dir(rootProject.file("third_party/wgpu_native_android"))
 commandLine("python3",rootProject.file("tools/jsfr/prepare_android_runtime.py"),"--output",rootProject.file("third_party/wgpu_native_android"))
}
tasks.configureEach { if(name.startsWith("configureCMake")||name=="preBuild")dependsOn(prepareRuntime) }
android {
 namespace="com.example.rawsoftwareisp"
 compileSdk=35
 buildToolsVersion="36.0.0"
 ndkVersion="26.1.10909125"
 defaultConfig {
  applicationId="com.example.jsfrdemo"
  minSdk=26;targetSdk=35
  versionCode=1;versionName="1.0.0"
  ndk { abiFilters.add("arm64-v8a") }
  testInstrumentationRunner="com.example.rawsoftwareisp.DemoSmokeInstrumentation"
  externalNativeBuild { cmake { cppFlags += listOf("-std=c++17","-O3");arguments += "-DANDROID_STL=c++_shared" } }
 }
 buildFeatures { buildConfig=true }
 compileOptions { sourceCompatibility=JavaVersion.VERSION_17;targetCompatibility=JavaVersion.VERSION_17 }
 externalNativeBuild { cmake { path=file("src/main/cpp/CMakeLists.txt");version="3.22.1" } }
 sourceSets { getByName("main") { jniLibs.directories.add(rootProject.file("third_party/wgpu_native_android/jni").path) } }
 buildTypes {
  getByName("release") { isMinifyEnabled=true;isShrinkResources=true;proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"),"proguard-rules.pro") }
  getByName("debug") { applicationIdSuffix=".debug" }
  create("internalRelease") { initWith(getByName("release"));signingConfig=signingConfigs.getByName("debug");applicationIdSuffix=".internal" }
 }
 testBuildType=providers.gradleProperty("ispTestBuildType").orElse("internalRelease").get()
}
dependencies { implementation("androidx.heifwriter:heifwriter:1.1.0") }
