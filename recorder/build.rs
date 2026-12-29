fn main() {
    // Use the same header probes as ffmpeg-next, including for cross builds.
    for version in ["6_0", "6_1", "7_0", "7_1"] {
        println!("cargo::rustc-check-cfg=cfg(ffmpeg_{version})");
        if std::env::var(format!("DEP_FFMPEG_FFMPEG_{version}")).as_deref() == Ok("true") {
            println!("cargo::rustc-cfg=ffmpeg_{version}");
        }
    }
}
