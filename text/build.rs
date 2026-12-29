fn main() {
    // Leptonica distributions expose either -llept or -lleptonica via lept.pc.
    pkg_config::probe_library("lept").expect("Install Leptonica development files");
}
