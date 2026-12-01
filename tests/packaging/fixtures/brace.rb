class Brace < Formula
  desc "Cargo-style command-line front end for CMake projects"
  homepage "https://github.com/KrzysztofDomanski/brace"
  url "https://github.com/KrzysztofDomanski/brace/releases/download/v0.0.1/brace-0.0.1-Darwin-arm64.tar.gz"
  sha256 "923b7e3846378dec16442662f79d2769c5e949ccd698cb56ab58f223f1068322"
  license "MIT"

  # brace has one build per OS. `depends_on arch:` stops any other CPU with
  # Homebrew's "architecture is required" message before anything is downloaded.
  on_macos do
    depends_on arch: :arm64
    # The release is built with macOS 13 as its minimum, so older Macs get
    # Homebrew's version message instead of a binary that will not start.
    depends_on macos: :ventura
  end

  on_linux do
    depends_on arch: :x86_64

    # brew style refuses `url` directly inside `on_linux`; one level deeper is allowed.
    on_intel do
      url "https://github.com/KrzysztofDomanski/brace/releases/download/v0.0.1/brace-0.0.1-Linux-x86_64.tar.gz"
      sha256 "e5bae851711f7a9f973e01f0aa1460dc3d8b8f18eadc58e5686c1d8dc678b10f"
    end
  end

  def install
    bin.install "bin/brace"
    doc.install "share/doc/brace/README.md"
  end

  test do
    assert_equal "brace #{version}", shell_output("#{bin}/brace --version").strip
  end
end
