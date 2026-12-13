#!/bin/bash
until [ -z "$(pgrep -x q2proded)" ]; do sleep 4; done; sleep 8
