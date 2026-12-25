FROM python:3.13.1
WORKDIR /usr/local/app
ARG GIT_SHA
LABEL git-sha=$GIT_SHA
# Extra compiler flags. By default the C++ code is built for the CPU of the machine that
# builds the image, so set this to run the image elsewhere, e.g. -march=x86-64-v3.
ARG BUILD_FLAGS=""

RUN git clone https://github.com/danvk/hybrid-boggle.git && \
    cd hybrid-boggle && \
    git reset --hard $GIT_SHA && \
    python -m venv venv && \
    . venv/bin/activate && \
    pip install poetry && \
    poetry install && \
    ./build.sh $BUILD_FLAGS && \
    poetry run pytest
