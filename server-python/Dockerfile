FROM python:3.11-slim

WORKDIR /app

RUN pip install --no-cache-dir mysql-connector-python

COPY server.py .

EXPOSE 5001

CMD ["python", "-u", "server.py"]
