# SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Licznik działających bramek (za nginx strony, ścieżki /api/ping i /api/stats).
FROM python:3.12-alpine
RUN mkdir /data && chown 65534:65534 /data
COPY stats_server.py /app/stats_server.py
USER 65534:65534
ENV PYTHONUNBUFFERED=1
EXPOSE 8000
CMD ["python3", "-I", "/app/stats_server.py"]
