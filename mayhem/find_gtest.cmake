# Injected via CMAKE_PROJECT_gemma_INCLUDE by mayhem/build.sh: upstream's test block links
# GTest::Main but leaves finding GTest to the includer. Use Debian's libgtest-dev (offline).
find_package(GTest REQUIRED)
